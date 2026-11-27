//! End-to-end checks that the built binary speaks the loopback protocols and
//! the stdio MCP surface. The mock module stands in for the real one.

use std::io::Write;
use std::net::TcpStream;
use std::process::{Command, Stdio};
use std::thread;
use std::time::{Duration, Instant};

use workbench::json::{self, Value};
use workbench::mock::{MockConsoleClient, MockModule};

const BIN: &str = env!("CARGO_BIN_EXE_executor-workbench");

fn free_port() -> u16 {
    let listener = std::net::TcpListener::bind("127.0.0.1:0").expect("bind ephemeral");
    listener.local_addr().expect("local addr").port()
}

fn wait_for_listener(port: u16) {
    let deadline = Instant::now() + Duration::from_secs(3);
    loop {
        if TcpStream::connect(("127.0.0.1", port)).is_ok() {
            return;
        }
        assert!(Instant::now() < deadline, "nothing bound 127.0.0.1:{port}");
        thread::sleep(Duration::from_millis(10));
    }
}

#[test]
fn exec_cli_sends_stdin_script_and_reports_json() {
    let module = MockModule::start().expect("mock module");
    let mut child = Command::new(BIN)
        .args(["exec", "-", "--json", "--port", &module.port().to_string()])
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .expect("spawn exec");
    child
        .stdin
        .take()
        .expect("stdin")
        .write_all(b"print('cli')")
        .expect("write stdin");
    let output = child.wait_with_output().expect("wait");
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let document = json::parse(String::from_utf8_lossy(&output.stdout).trim()).expect("status JSON");
    assert_eq!(document.get("ok").and_then(Value::as_bool), Some(true));
    assert_eq!(document.get("bytes").and_then(Value::as_u64), Some(12));
    assert!(module.wait_for_scripts(1, Duration::from_secs(2)));
    assert_eq!(module.scripts(), vec![b"print('cli')".to_vec()]);
}

#[test]
fn console_cli_prints_jsonl_and_exits_at_the_limit() {
    let port = free_port();
    let child = Command::new(BIN)
        .args(["console", "--port", &port.to_string(), "--limit", "2"])
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .expect("spawn console");
    wait_for_listener(port);

    let mut mock = MockConsoleClient::connect(port).expect("connect console");
    mock.send(workbench::console::LEVEL_PRINT, b"hello").expect("send print");
    mock.send(workbench::console::LEVEL_ERROR, b"boom").expect("send error");
    drop(mock);

    let output = child.wait_with_output().expect("wait");
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8(output.stdout).expect("utf-8");
    let lines: Vec<&str> = stdout.lines().collect();
    assert_eq!(lines.len(), 2, "stdout: {stdout}");
    let first = json::parse(lines[0]).expect("first frame JSON");
    assert_eq!(first.get("message").and_then(Value::as_str), Some("hello"));
    assert_eq!(first.get("level").and_then(Value::as_str), Some("print"));
    assert_eq!(first.get("seq").and_then(Value::as_u64), Some(1));
    let second = json::parse(lines[1]).expect("second frame JSON");
    assert_eq!(second.get("level").and_then(Value::as_str), Some("error"));
}

#[test]
fn status_cli_reports_reachable_exec_and_free_console_port() {
    let module = MockModule::start().expect("mock module");
    let console_port = free_port();
    let output = Command::new(BIN)
        .args([
            "status",
            "--json",
            "--exec-port",
            &module.port().to_string(),
            "--console-port",
            &console_port.to_string(),
        ])
        .output()
        .expect("run status");
    assert!(output.status.success());
    let document = json::parse(String::from_utf8_lossy(&output.stdout).trim()).expect("status JSON");
    assert_eq!(
        document.get("exec").and_then(|exec| exec.get("reachable")).and_then(Value::as_bool),
        Some(true)
    );
    assert_eq!(
        document.get("console").and_then(|console| console.get("in_use")).and_then(Value::as_bool),
        Some(false)
    );
}

#[test]
fn mcp_cli_answers_initialize_over_stdio() {
    let mut child = Command::new(BIN)
        .args(["mcp", "--no-console-listener", "--exec-port", "1"])
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .expect("spawn mcp");
    let mut stdin = child.stdin.take().expect("stdin");
    stdin
        .write_all(
            b"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{}}\n\
              {\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n",
        )
        .expect("write mcp requests");
    drop(stdin);

    let output = child.wait_with_output().expect("wait");
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8(output.stdout).expect("utf-8");
    let lines: Vec<&str> = stdout.lines().collect();
    assert_eq!(lines.len(), 2, "stdout: {stdout}");
    let initialize = json::parse(lines[0]).expect("initialize JSON");
    assert_eq!(
        initialize
            .get("result")
            .and_then(|result| result.get("serverInfo"))
            .and_then(|info| info.get("name"))
            .and_then(Value::as_str),
        Some("executor-workbench")
    );
    let tools = json::parse(lines[1]).expect("tools JSON");
    assert_eq!(
        tools
            .get("result")
            .and_then(|result| result.get("tools"))
            .and_then(Value::as_array)
            .map(<[Value]>::len),
        Some(3)
    );
}

#[test]
fn exec_cli_fails_cleanly_when_nothing_is_listening() {
    let port = free_port();
    let mut child = Command::new(BIN)
        .args(["exec", "-", "--json", "--port", &port.to_string()])
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .expect("spawn exec");
    child
        .stdin
        .take()
        .expect("stdin")
        .write_all(b"return 0")
        .expect("write stdin");
    let output = child.wait_with_output().expect("wait");
    assert_eq!(output.status.code(), Some(1));
    let document = json::parse(String::from_utf8_lossy(&output.stdout).trim()).expect("error JSON");
    assert_eq!(document.get("ok").and_then(Value::as_bool), Some(false));
    assert!(document.get("error").and_then(Value::as_str).is_some());
}
