//! Stdio MCP server (JSON-RPC 2.0) for the workbench.
//!
//! Framing: one complete JSON object per line on stdin, one JSON response per
//! line on stdout. No Content-Length headers are used. stdout carries protocol
//! traffic only; diagnostics go to stderr.

use std::io::{self, BufRead, Write};
use std::time::Duration;

use crate::console::{run_listener, ConsoleBuffer, ConsoleFrame, ConsoleListener};
use crate::json::Value;
use crate::protocol::{probe_exec, ExecClient, DEFAULT_CONSOLE_PORT, DEFAULT_EXEC_PORT};

pub const SERVER_NAME: &str = "executor-workbench";
pub const SERVER_VERSION: &str = env!("CARGO_PKG_VERSION");
pub const PROTOCOL_VERSION: &str = "2025-06-18";
pub const DEFAULT_CONSOLE_TAIL: usize = 50;
pub const MAX_CONSOLE_TAIL: usize = 1000;

const NULL_VALUE: Value = Value::Null;

#[derive(Clone, Debug)]
pub struct McpConfig {
    pub exec_port: u16,
    pub console_port: u16,
    pub console_listener: bool,
}

impl Default for McpConfig {
    fn default() -> Self {
        Self {
            exec_port: DEFAULT_EXEC_PORT,
            console_port: DEFAULT_CONSOLE_PORT,
            console_listener: true,
        }
    }
}

#[derive(Debug, Clone)]
pub struct RpcError {
    pub code: i64,
    pub message: String,
}

impl RpcError {
    fn new(code: i64, message: impl Into<String>) -> Self {
        Self {
            code,
            message: message.into(),
        }
    }
}

pub struct McpServer {
    exec: ExecClient,
    buffer: ConsoleBuffer,
    exec_port: u16,
    console_port: u16,
    console_bound: bool,
}

impl McpServer {
    pub fn start(config: McpConfig) -> Self {
        Self::start_with_buffer(config, ConsoleBuffer::default())
    }

    pub fn start_with_buffer(config: McpConfig, buffer: ConsoleBuffer) -> Self {
        let mut console_port = config.console_port;
        let mut console_bound = false;
        if config.console_listener {
            if let Ok(listener) = ConsoleListener::bind(config.console_port) {
                if let Ok(actual) = listener.port() {
                    console_port = actual;
                    console_bound = true;
                    let shared = buffer.clone();
                    std::thread::spawn(move || {
                        let _ = run_listener(listener, shared);
                    });
                }
            }
        }
        Self {
            exec: ExecClient::new(config.exec_port),
            buffer,
            exec_port: config.exec_port,
            console_port,
            console_bound,
        }
    }

    pub fn buffer(&self) -> &ConsoleBuffer {
        &self.buffer
    }

    pub fn exec_port(&self) -> u16 {
        self.exec_port
    }

    pub fn console_port(&self) -> u16 {
        self.console_port
    }

    pub fn console_bound(&self) -> bool {
        self.console_bound
    }

    /// Handle one JSON-RPC line. Returns the response line when a response is
    /// due; notifications and handled notifications return None.
    pub fn handle_line(&mut self, line: &str) -> Option<String> {
        let request = match crate::json::parse(line) {
            Ok(value) => value,
            Err(error) => return Some(render_error(&NULL_VALUE, -32700, &format!("parse error: {error}"))),
        };
        if request.as_object().is_none() {
            return Some(render_error(
                &NULL_VALUE,
                -32600,
                "invalid request: expected a JSON object",
            ));
        }
        let id = request.get("id").cloned();
        if request.get("jsonrpc").and_then(Value::as_str) != Some("2.0") {
            return Some(render_error(
                id.as_ref().unwrap_or(&NULL_VALUE),
                -32600,
                "invalid request: jsonrpc must be \"2.0\"",
            ));
        }
        let Some(method) = request.get("method").and_then(Value::as_str).map(str::to_string) else {
            return Some(render_error(
                id.as_ref().unwrap_or(&NULL_VALUE),
                -32600,
                "invalid request: missing method",
            ));
        };
        let params = request.get("params").cloned();

        let outcome = match method.as_str() {
            "initialize" => Ok(initialize_result()),
            "notifications/initialized" => return None,
            "ping" => Ok(Value::object(Vec::new())),
            "tools/list" => Ok(Value::object(vec![(
                "tools",
                Value::Array(tool_definitions()),
            )])),
            "tools/call" => self.tools_call(params.as_ref()),
            other => Err(RpcError::new(-32601, format!("method not found: {other}"))),
        };

        match outcome {
            Ok(result) => id.as_ref().map(|id| render_result(id, &result)),
            Err(error) => match &id {
                Some(id) => Some(render_error(id, error.code, &error.message)),
                None => None,
            },
        }
    }

    pub fn run_stdio<R: BufRead, W: Write>(&mut self, input: R, output: &mut W) -> io::Result<()> {
        for line in input.lines() {
            let line = line?;
            let line = line.trim();
            if line.is_empty() {
                continue;
            }
            if let Some(response) = self.handle_line(line) {
                writeln!(output, "{response}")?;
                output.flush()?;
            }
        }
        Ok(())
    }

    fn tools_call(&mut self, params: Option<&Value>) -> Result<Value, RpcError> {
        let Some(Value::Object(entries)) = params else {
            return Err(RpcError::new(
                -32602,
                "invalid params: expected an object with name and arguments",
            ));
        };
        let name = entries
            .iter()
            .find(|(key, _)| key == "name")
            .and_then(|(_, value)| value.as_str())
            .ok_or_else(|| RpcError::new(-32602, "invalid params: missing tool name"))?
            .to_string();
        let arguments: &Value = match entries.iter().find(|(key, _)| key == "arguments") {
            None => &NULL_VALUE,
            Some((_, value)) if value.is_null() => &NULL_VALUE,
            Some((_, value)) if value.as_object().is_some() => value,
            Some(_) => {
                return Err(RpcError::new(
                    -32602,
                    "invalid params: arguments must be an object",
                ))
            }
        };

        match name.as_str() {
            "execute_luau" => Ok(self.tool_execute_luau(arguments)),
            "console_tail" => Ok(self.tool_console_tail(arguments)),
            "runtime_status" => Ok(self.tool_runtime_status()),
            other => Err(RpcError::new(-32602, format!("unknown tool: {other}"))),
        }
    }

    fn tool_execute_luau(&self, arguments: &Value) -> Value {
        let Some(script) = arguments.get("script").and_then(Value::as_str) else {
            return tool_failure("execute_luau requires a string argument named script");
        };
        match self.exec.send_script(script.as_bytes()) {
            Ok(bytes) => tool_success(&Value::object(vec![
                ("ok", Value::Bool(true)),
                ("bytes", Value::number(bytes as f64)),
                ("exec_port", Value::number(self.exec_port as f64)),
            ])),
            Err(error) => tool_failure(&format!("execute_luau failed: {error}")),
        }
    }

    fn tool_console_tail(&self, arguments: &Value) -> Value {
        let limit = arguments
            .get("limit")
            .and_then(Value::as_u64)
            .map(|value| value as usize)
            .unwrap_or(DEFAULT_CONSOLE_TAIL)
            .clamp(1, MAX_CONSOLE_TAIL);
        let frames = match arguments.get("since_seq").and_then(Value::as_u64) {
            Some(since) => self.buffer.tail_since(limit, since),
            None => self.buffer.tail(limit),
        };
        let rendered: Vec<Value> = frames
            .iter()
            .map(|(seq, frame)| frame.to_json(*seq))
            .collect();
        tool_success(&Value::object(vec![
            ("count", Value::number(rendered.len() as f64)),
            ("frames", Value::Array(rendered)),
        ]))
    }

    fn tool_runtime_status(&self) -> Value {
        let last_seq = match self.buffer.last_seq() {
            Some(seq) => Value::number(seq as f64),
            None => Value::Null,
        };
        tool_success(&Value::object(vec![
            ("name", Value::string(SERVER_NAME)),
            ("version", Value::string(SERVER_VERSION)),
            ("pid", Value::number(std::process::id() as f64)),
            (
                "exec",
                Value::object(vec![
                    ("port", Value::number(self.exec_port as f64)),
                    (
                        "reachable",
                        Value::Bool(probe_exec(self.exec_port, Duration::from_millis(150))),
                    ),
                ]),
            ),
            (
                "console",
                Value::object(vec![
                    ("port", Value::number(self.console_port as f64)),
                    ("listener_bound", Value::Bool(self.console_bound)),
                    ("buffered_frames", Value::number(self.buffer.len() as f64)),
                    ("last_seq", last_seq),
                ]),
            ),
        ]))
    }
}

fn initialize_result() -> Value {
    Value::object(vec![
        ("protocolVersion", Value::string(PROTOCOL_VERSION)),
        (
            "capabilities",
            Value::object(vec![(
                "tools",
                Value::object(vec![("listChanged", Value::Bool(false))]),
            )]),
        ),
        (
            "serverInfo",
            Value::object(vec![
                ("name", Value::string(SERVER_NAME)),
                ("version", Value::string(SERVER_VERSION)),
            ]),
        ),
        (
            "instructions",
            Value::string(
                "Loopback workbench for the executor rebuild. execute_luau sends Luau source to the module on 127.0.0.1:1212; console_tail reads frames buffered from 127.0.0.1:1213; runtime_status reports ports and buffering. One JSON object per line on stdio.",
            ),
        ),
    ])
}

fn tool_definitions() -> Vec<Value> {
    vec![
        Value::object(vec![
            ("name", Value::string("execute_luau")),
            (
                "description",
                Value::string(
                    "Send one Luau script to the module's 1212 listener. Returns the byte count taken by the socket; execution is asynchronous.",
                ),
            ),
            (
                "inputSchema",
                Value::object(vec![
                    ("type", Value::string("object")),
                    ("additionalProperties", Value::Bool(false)),
                    (
                        "properties",
                        Value::object(vec![(
                            "script",
                            Value::object(vec![
                                ("type", Value::string("string")),
                                (
                                    "description",
                                    Value::string("Luau source, 1 byte to 8 MiB."),
                                ),
                            ]),
                        )]),
                    ),
                    ("required", Value::Array(vec![Value::string("script")])),
                ]),
            ),
        ]),
        Value::object(vec![
            ("name", Value::string("console_tail")),
            (
                "description",
                Value::string("Return buffered console frames as JSON, oldest first."),
            ),
            (
                "inputSchema",
                Value::object(vec![
                    ("type", Value::string("object")),
                    ("additionalProperties", Value::Bool(false)),
                    (
                        "properties",
                        Value::object(vec![
                            (
                                "limit",
                                Value::object(vec![
                                    ("type", Value::string("integer")),
                                    ("minimum", Value::number(1.0)),
                                    ("maximum", Value::number(MAX_CONSOLE_TAIL as f64)),
                                    ("default", Value::number(DEFAULT_CONSOLE_TAIL as f64)),
                                ]),
                            ),
                            (
                                "since_seq",
                                Value::object(vec![
                                    ("type", Value::string("integer")),
                                    ("minimum", Value::number(0.0)),
                                ]),
                            ),
                        ]),
                    ),
                ]),
            ),
        ]),
        Value::object(vec![
            ("name", Value::string("runtime_status")),
            (
                "description",
                Value::string(
                    "Report workbench ports, whether the 1212 listener answers, and how many console frames are buffered.",
                ),
            ),
            (
                "inputSchema",
                Value::object(vec![
                    ("type", Value::string("object")),
                    ("additionalProperties", Value::Bool(false)),
                    ("properties", Value::object(Vec::new())),
                ]),
            ),
        ]),
    ]
}

fn tool_success(payload: &Value) -> Value {
    Value::object(vec![
        (
            "content",
            Value::Array(vec![Value::object(vec![
                ("type", Value::string("text")),
                ("text", Value::string(payload.to_string())),
            ])]),
        ),
        ("isError", Value::Bool(false)),
    ])
}

fn tool_failure(message: &str) -> Value {
    Value::object(vec![
        (
            "content",
            Value::Array(vec![Value::object(vec![
                ("type", Value::string("text")),
                ("text", Value::string(message)),
            ])]),
        ),
        ("isError", Value::Bool(true)),
    ])
}

fn render_result(id: &Value, result: &Value) -> String {
    Value::object(vec![
        ("jsonrpc", Value::string("2.0")),
        ("id", id.clone()),
        ("result", result.clone()),
    ])
    .to_string()
}

fn render_error(id: &Value, code: i64, message: &str) -> String {
    Value::object(vec![
        ("jsonrpc", Value::string("2.0")),
        ("id", id.clone()),
        (
            "error",
            Value::object(vec![
                ("code", Value::number(code as f64)),
                ("message", Value::string(message)),
            ]),
        ),
    ])
    .to_string()
}

/// Console frames pushed by the module's console stream. Kept here so the MCP
/// server and tests agree on the shape.
pub fn frame_json(frame: &ConsoleFrame, seq: u64) -> Value {
    frame.to_json(seq)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn server_without_console() -> McpServer {
        McpServer::start(McpConfig {
            exec_port: 1,
            console_port: 0,
            console_listener: false,
        })
    }

    #[test]
    fn initialize_lists_tools_and_handles_notifications() {
        let mut server = server_without_console();
        let response = server
            .handle_line(r#"{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}"#)
            .expect("initialize response");
        let value = crate::json::parse(&response).expect("parse");
        assert_eq!(
            value.get("result").and_then(|result| result.get("serverInfo")).and_then(|info| info.get("name")).and_then(Value::as_str),
            Some(SERVER_NAME)
        );
        assert!(server
            .handle_line(r#"{"jsonrpc":"2.0","method":"notifications/initialized"}"#)
            .is_none());

        let response = server
            .handle_line(r#"{"jsonrpc":"2.0","id":2,"method":"tools/list"}"#)
            .expect("tools response");
        let value = crate::json::parse(&response).expect("parse");
        let tools = value
            .get("result")
            .and_then(|result| result.get("tools"))
            .and_then(Value::as_array)
            .expect("tools array");
        assert_eq!(tools.len(), 3);
    }

    #[test]
    fn rejects_bad_json_and_unknown_methods() {
        let mut server = server_without_console();
        let response = server.handle_line("{nope").expect("parse error response");
        let value = crate::json::parse(&response).expect("parse");
        assert_eq!(
            value.get("error").and_then(|error| error.get("code")).and_then(Value::as_f64),
            Some(-32700.0)
        );

        let response = server
            .handle_line(r#"{"jsonrpc":"2.0","id":9,"method":"does/not/exist"}"#)
            .expect("method error response");
        let value = crate::json::parse(&response).expect("parse");
        assert_eq!(
            value.get("error").and_then(|error| error.get("code")).and_then(Value::as_f64),
            Some(-32601.0)
        );
    }
}
