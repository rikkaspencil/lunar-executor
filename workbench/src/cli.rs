//! Command line surface: exec, console, status, mcp.

use std::io::{self, Read, Write};
use std::time::Duration;

use crate::console::ConsoleListener;
use crate::json::Value;
use crate::mcp::{McpConfig, McpServer, SERVER_VERSION};
use crate::protocol::{
    probe_exec, ExecClient, DEFAULT_CONSOLE_PORT, DEFAULT_EXEC_PORT, MAX_SCRIPT_BYTES,
};

pub const USAGE: &str = "executor-workbench 0.1.0
Loopback workbench for the executor rebuild. Nothing leaves 127.0.0.1.

Usage:
  executor-workbench exec <file|-> [--json] [--port 1212]
  executor-workbench console [--port 1213] [--limit N]
  executor-workbench status [--json] [--exec-port 1212] [--console-port 1213]
  executor-workbench mcp [--exec-port 1212] [--console-port 1213] [--no-console-listener]
  executor-workbench help

Commands:
  exec     Read a Luau script (or stdin) and send it to the module on 1212.
  console  Listen on 1213 and print console frames as JSONL.
  status   Probe 1212 and report whether 1213 is free or in use.
  mcp      Serve MCP over stdio: initialize, tools/list, tools/call.";

pub fn run(args: Vec<String>) -> i32 {
    let Some((command, rest)) = args.split_first() else {
        eprintln!("{USAGE}");
        return 2;
    };
    let result = match command.as_str() {
        "exec" => cmd_exec(rest),
        "console" => cmd_console(rest),
        "status" => cmd_status(rest),
        "mcp" => cmd_mcp(rest),
        "help" | "--help" | "-h" => {
            println!("{USAGE}");
            return 0;
        }
        other => {
            eprintln!("unknown command: {other}\n");
            eprintln!("{USAGE}");
            return 2;
        }
    };
    match result {
        Ok(code) => code,
        Err(message) => {
            eprintln!("error: {message}");
            1
        }
    }
}

#[derive(Debug, Default)]
struct Flags {
    json: bool,
    help: bool,
    port: Option<u16>,
    exec_port: Option<u16>,
    console_port: Option<u16>,
    limit: Option<usize>,
    no_console_listener: bool,
    positional: Vec<String>,
}

fn parse_flags(args: &[String]) -> Result<Flags, String> {
    let mut flags = Flags::default();
    let mut index = 0;
    while index < args.len() {
        let argument = args[index].as_str();
        match argument {
            "--json" => flags.json = true,
            "--help" | "-h" => flags.help = true,
            "--no-console-listener" => flags.no_console_listener = true,
            "--port" => flags.port = Some(next_u16(args, &mut index, "--port")?),
            "--exec-port" => flags.exec_port = Some(next_u16(args, &mut index, "--exec-port")?),
            "--console-port" => {
                flags.console_port = Some(next_u16(args, &mut index, "--console-port")?)
            }
            "--limit" => flags.limit = Some(next_usize(args, &mut index, "--limit")?),
            other if other.starts_with("--") => return Err(format!("unknown flag: {other}")),
            _ => flags.positional.push(args[index].clone()),
        }
        index += 1;
    }
    Ok(flags)
}

fn next_value<'a>(args: &'a [String], index: &mut usize, flag: &str) -> Result<&'a str, String> {
    *index += 1;
    args.get(*index)
        .map(String::as_str)
        .ok_or_else(|| format!("{flag} needs a value"))
}

fn next_u16(args: &[String], index: &mut usize, flag: &str) -> Result<u16, String> {
    let raw = next_value(args, index, flag)?;
    raw.parse::<u16>()
        .map_err(|_| format!("{flag} needs a port number, got {raw}"))
}

fn next_usize(args: &[String], index: &mut usize, flag: &str) -> Result<usize, String> {
    let raw = next_value(args, index, flag)?;
    raw.parse::<usize>()
        .map_err(|_| format!("{flag} needs a count, got {raw}"))
}

fn cmd_exec(args: &[String]) -> Result<i32, String> {
    let flags = parse_flags(args)?;
    if flags.help {
        println!("exec usage: executor-workbench exec <file|-> [--json] [--port 1212]");
        return Ok(0);
    }
    if flags.positional.len() != 1 {
        return Err("exec takes exactly one script path, or - for stdin".to_string());
    }
    let source = flags.positional[0].as_str();
    let port = flags.port.or(flags.exec_port).unwrap_or(DEFAULT_EXEC_PORT);
    let script = read_script(source)?;
    let client = ExecClient::new(port).with_timeout(Duration::from_millis(1500));
    match client.send_script(&script) {
        Ok(bytes) => {
            if flags.json {
                println!(
                    "{}",
                    Value::object(vec![
                        ("ok", Value::Bool(true)),
                        ("port", Value::number(port as f64)),
                        ("bytes", Value::number(bytes as f64)),
                    ])
                );
            } else {
                println!("sent {bytes} bytes to 127.0.0.1:{port}");
            }
            Ok(0)
        }
        Err(error) => {
            let message = error.to_string();
            if flags.json {
                println!(
                    "{}",
                    Value::object(vec![
                        ("ok", Value::Bool(false)),
                        ("port", Value::number(port as f64)),
                        ("error", Value::string(&message)),
                    ])
                );
                Ok(1)
            } else {
                Err(message)
            }
        }
    }
}

fn cmd_console(args: &[String]) -> Result<i32, String> {
    let flags = parse_flags(args)?;
    if flags.help {
        println!("console usage: executor-workbench console [--port 1213] [--limit N]");
        return Ok(0);
    }
    let port = flags
        .port
        .or(flags.console_port)
        .unwrap_or(DEFAULT_CONSOLE_PORT);
    let listener =
        ConsoleListener::bind(port).map_err(|error| format!("bind 127.0.0.1:{port}: {error}"))?;
    let actual = listener
        .port()
        .map_err(|error| format!("resolve listener port: {error}"))?;
    eprintln!("console: listening on 127.0.0.1:{actual} (JSONL, Ctrl+C to stop)");
    let stdout = io::stdout();
    let mut output = stdout.lock();
    let mut seq: u64 = 0;
    let mut emitted: usize = 0;
    loop {
        let mut client = listener
            .accept()
            .map_err(|error| format!("accept on 127.0.0.1:{actual}: {error}"))?;
        loop {
            match client.read_frame() {
                Ok(Some(frame)) => {
                    seq += 1;
                    output
                        .write_all(frame.to_jsonl(seq).as_bytes())
                        .map_err(|error| format!("write stdout: {error}"))?;
                    output
                        .flush()
                        .map_err(|error| format!("flush stdout: {error}"))?;
                    emitted += 1;
                    if flags.limit.is_some_and(|limit| limit > 0 && emitted >= limit) {
                        return Ok(0);
                    }
                }
                Ok(None) => break,
                Err(error) => {
                    eprintln!("console: {error}");
                    break;
                }
            }
        }
    }
}

fn cmd_status(args: &[String]) -> Result<i32, String> {
    let flags = parse_flags(args)?;
    if flags.help {
        println!(
            "status usage: executor-workbench status [--json] [--exec-port 1212] [--console-port 1213]"
        );
        return Ok(0);
    }
    let exec_port = flags.exec_port.or(flags.port).unwrap_or(DEFAULT_EXEC_PORT);
    let console_port = flags.console_port.unwrap_or(DEFAULT_CONSOLE_PORT);
    let exec_reachable = probe_exec(exec_port, Duration::from_millis(300));
    let console_in_use = ConsoleListener::bind(console_port).is_err();
    let document = Value::object(vec![
        ("ok", Value::Bool(true)),
        ("version", Value::string(SERVER_VERSION)),
        (
            "exec",
            Value::object(vec![
                ("port", Value::number(exec_port as f64)),
                ("reachable", Value::Bool(exec_reachable)),
            ]),
        ),
        (
            "console",
            Value::object(vec![
                ("port", Value::number(console_port as f64)),
                ("in_use", Value::Bool(console_in_use)),
            ]),
        ),
    ]);
    if flags.json {
        println!("{document}");
    } else {
        println!(
            "exec     127.0.0.1:{exec_port}  {}",
            if exec_reachable { "reachable" } else { "unreachable" }
        );
        println!(
            "console  127.0.0.1:{console_port}  {}",
            if console_in_use {
                "in use (a console consumer is listening)"
            } else {
                "free"
            }
        );
    }
    Ok(0)
}

fn cmd_mcp(args: &[String]) -> Result<i32, String> {
    let flags = parse_flags(args)?;
    if flags.help {
        println!(
            "mcp usage: executor-workbench mcp [--exec-port 1212] [--console-port 1213] [--no-console-listener]"
        );
        return Ok(0);
    }
    if !flags.positional.is_empty() {
        return Err("mcp takes no positional arguments".to_string());
    }
    let exec_port = flags.exec_port.or(flags.port).unwrap_or(DEFAULT_EXEC_PORT);
    let console_port = flags.console_port.unwrap_or(DEFAULT_CONSOLE_PORT);
    let config = McpConfig {
        exec_port,
        console_port,
        console_listener: !flags.no_console_listener,
    };
    let mut server = McpServer::start(config);
    let console_state = if server.console_bound() {
        format!("bound on 127.0.0.1:{}", server.console_port())
    } else if flags.no_console_listener {
        "disabled".to_string()
    } else {
        format!("unavailable on 127.0.0.1:{console_port}")
    };
    eprintln!(
        "mcp: stdio JSON-RPC 2.0, one JSON object per line; exec 127.0.0.1:{exec_port}; console listener {console_state}"
    );
    let stdin = io::stdin();
    let mut stdout = io::stdout();
    server
        .run_stdio(stdin.lock(), &mut stdout)
        .map_err(|error| format!("stdio: {error}"))?;
    Ok(0)
}

fn read_script(source: &str) -> Result<Vec<u8>, String> {
    let bytes = if source == "-" {
        let mut buffer = Vec::new();
        io::stdin()
            .lock()
            .read_to_end(&mut buffer)
            .map_err(|error| format!("read stdin: {error}"))?;
        buffer
    } else {
        std::fs::read(source).map_err(|error| format!("read {source}: {error}"))?
    };
    if bytes.is_empty() {
        return Err("script is empty".to_string());
    }
    if bytes.len() > MAX_SCRIPT_BYTES {
        return Err(format!(
            "script is {} bytes, the cap is {} bytes",
            bytes.len(),
            MAX_SCRIPT_BYTES
        ));
    }
    Ok(bytes)
}
