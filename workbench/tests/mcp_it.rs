//! Integration tests for the stdio MCP surface, driven through the mock module.

use std::io::Cursor;
use std::thread;
use std::time::{Duration, Instant};

use workbench::json::{self, Value};
use workbench::mcp::{McpConfig, McpServer};
use workbench::mock::{sample_console_frames, MockModule};

fn server_without_console() -> McpServer {
    McpServer::start(McpConfig {
        exec_port: 1,
        console_port: 0,
        console_listener: false,
    })
}

fn parse(response: &str) -> Value {
    json::parse(response).expect("valid JSON-RPC response")
}

fn tool_text(response: &Value) -> &str {
    response
        .get("result")
        .and_then(|result| result.get("content"))
        .and_then(Value::as_array)
        .and_then(|items| items.first())
        .and_then(|item| item.get("text"))
        .and_then(Value::as_str)
        .expect("tool text content")
}

fn tool_is_error(response: &Value) -> bool {
    response
        .get("result")
        .and_then(|result| result.get("isError"))
        .and_then(Value::as_bool)
        .expect("isError flag")
}

#[test]
fn initialize_reports_server_info_and_capabilities() {
    let mut server = server_without_console();
    let response = parse(
        &server
            .handle_line(r#"{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"test","version":"0"}}}"#)
            .expect("initialize response"),
    );
    assert_eq!(
        response
            .get("result")
            .and_then(|result| result.get("serverInfo"))
            .and_then(|info| info.get("name"))
            .and_then(Value::as_str),
        Some("executor-workbench")
    );
    assert!(response
        .get("result")
        .and_then(|result| result.get("capabilities"))
        .and_then(|capabilities| capabilities.get("tools"))
        .is_some());
    assert!(server
        .handle_line(r#"{"jsonrpc":"2.0","method":"notifications/initialized"}"#)
        .is_none());
}

#[test]
fn tools_list_exposes_the_three_workbench_tools() {
    let mut server = server_without_console();
    let response = parse(
        &server
            .handle_line(r#"{"jsonrpc":"2.0","id":2,"method":"tools/list"}"#)
            .expect("tools response"),
    );
    let tools = response
        .get("result")
        .and_then(|result| result.get("tools"))
        .and_then(Value::as_array)
        .expect("tools array");
    let names: Vec<&str> = tools
        .iter()
        .filter_map(|tool| tool.get("name").and_then(Value::as_str))
        .collect();
    assert_eq!(names, vec!["execute_luau", "console_tail", "runtime_status"]);
    for tool in tools {
        assert_eq!(
            tool.get("inputSchema").and_then(|schema| schema.get("type")).and_then(Value::as_str),
            Some("object")
        );
    }
}

#[test]
fn execute_luau_reaches_the_mock_module_and_console_frames_land_in_the_buffer() {
    let mock = MockModule::start().expect("mock module");
    let mut server = McpServer::start(McpConfig {
        exec_port: mock.port(),
        console_port: 0,
        console_listener: true,
    });
    assert!(server.console_bound(), "console listener must bind");
    mock.route_console_to(server.console_port(), sample_console_frames());

    let response = parse(
        &server
            .handle_line(
                r#"{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"execute_luau","arguments":{"script":"print('hi')"}}}"#,
            )
            .expect("execute_luau response"),
    );
    assert!(!tool_is_error(&response));
    let payload = json::parse(tool_text(&response)).expect("payload JSON");
    assert_eq!(payload.get("ok").and_then(Value::as_bool), Some(true));
    assert_eq!(payload.get("bytes").and_then(Value::as_u64), Some(11));
    assert!(mock.wait_for_scripts(1, Duration::from_secs(2)));

    let buffer = server.buffer().clone();
    let deadline = Instant::now() + Duration::from_secs(3);
    while buffer.len() < 3 {
        assert!(Instant::now() < deadline, "console frames did not arrive");
        thread::sleep(Duration::from_millis(10));
    }

    let response = parse(
        &server
            .handle_line(r#"{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"console_tail","arguments":{"limit":10}}}"#)
            .expect("console_tail response"),
    );
    assert!(!tool_is_error(&response));
    let payload = json::parse(tool_text(&response)).expect("payload JSON");
    assert_eq!(payload.get("count").and_then(Value::as_u64), Some(3));
    let frames = payload.get("frames").and_then(Value::as_array).expect("frames");
    assert_eq!(
        frames[0].get("message").and_then(Value::as_str),
        Some("mock: script accepted")
    );
    assert_eq!(frames[0].get("level").and_then(Value::as_str), Some("print"));
    assert_eq!(frames[0].get("seq").and_then(Value::as_u64), Some(0));
    assert_eq!(
        frames[2].get("level").and_then(Value::as_str),
        Some("error")
    );

    let response = parse(
        &server
            .handle_line(r#"{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"runtime_status","arguments":{}}}"#)
            .expect("runtime_status response"),
    );
    assert!(!tool_is_error(&response));
    let payload = json::parse(tool_text(&response)).expect("payload JSON");
    assert_eq!(
        payload.get("exec").and_then(|exec| exec.get("reachable")).and_then(Value::as_bool),
        Some(true)
    );
    assert_eq!(
        payload.get("console").and_then(|console| console.get("listener_bound")).and_then(Value::as_bool),
        Some(true)
    );
}

#[test]
fn console_tail_since_seq_filters_older_frames() {
    let mut server = server_without_console();
    let buffer = server.buffer().clone();
    for index in 0..4u8 {
        buffer.push(workbench::console::ConsoleFrame::new(
            workbench::console::LEVEL_PRINT,
            format!("frame {index}"),
        ));
    }
    let response = parse(
        &server
            .handle_line(r#"{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"console_tail","arguments":{"limit":10,"since_seq":1}}}"#)
            .expect("console_tail response"),
    );
    let payload = json::parse(tool_text(&response)).expect("payload JSON");
    let frames = payload.get("frames").and_then(Value::as_array).expect("frames");
    assert_eq!(frames.len(), 2);
    assert_eq!(frames[0].get("seq").and_then(Value::as_u64), Some(2));
}

#[test]
fn tool_errors_use_iserror_and_bad_params_use_jsonrpc_errors() {
    let mut server = server_without_console();
    let response = parse(
        &server
            .handle_line(r#"{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"execute_luau","arguments":{"script":""}}}"#)
            .expect("empty script response"),
    );
    assert!(tool_is_error(&response));

    let response = parse(
        &server
            .handle_line(r#"{"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"nope"}}"#)
            .expect("unknown tool response"),
    );
    assert_eq!(
        response.get("error").and_then(|error| error.get("code")).and_then(Value::as_f64),
        Some(-32602.0)
    );

    let response = parse(
        &server
            .handle_line(r#"{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"console_tail","arguments":5}}"#)
            .expect("bad arguments response"),
    );
    assert_eq!(
        response.get("error").and_then(|error| error.get("code")).and_then(Value::as_f64),
        Some(-32602.0)
    );
}

#[test]
fn run_stdio_streams_one_response_line_per_request() {
    let mut server = server_without_console();
    let input = Cursor::new(
        b"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}\n\
          {\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n\
          {\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n"
            .to_vec(),
    );
    let mut output = Vec::new();
    server.run_stdio(input, &mut output).expect("stdio loop");
    let text = String::from_utf8(output).expect("utf-8 output");
    let lines: Vec<&str> = text.lines().collect();
    assert_eq!(lines.len(), 2, "notification must not produce a response: {text}");
    for line in lines {
        let value = json::parse(line).expect("each line is JSON");
        assert_eq!(value.get("jsonrpc").and_then(Value::as_str), Some("2.0"));
    }
}
