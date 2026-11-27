//! Test-only loopback stand-ins for the module.
//!
//! MockModule accepts the same request frame on an ephemeral port and, when
//! routed, connects to a console listener and pushes canned frames. It exists
//! so protocol and MCP tests run without Roblox and without the real module.

use std::io::{self, Read, Write};
use std::net::{Shutdown, TcpListener, TcpStream};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, Instant};

use crate::console::{encode_frame, ConsoleFrame, LEVEL_ERROR, LEVEL_INFO, LEVEL_PRINT};
use crate::protocol::{loopback, write_all, MAX_SCRIPT_BYTES};

type ConsoleRoute = Arc<Mutex<Option<(u16, Vec<ConsoleFrame>)>>>;

pub struct MockModule {
    port: u16,
    scripts: Arc<Mutex<Vec<Vec<u8>>>>,
    console_route: ConsoleRoute,
}

impl MockModule {
    pub fn start() -> io::Result<Self> {
        Self::start_on(0)
    }

    pub fn start_on(port: u16) -> io::Result<Self> {
        let listener = TcpListener::bind(loopback(port))?;
        let port = listener.local_addr()?.port();
        let scripts = Arc::new(Mutex::new(Vec::new()));
        let console_route: ConsoleRoute = Arc::new(Mutex::new(None));
        let shared_scripts = Arc::clone(&scripts);
        let shared_route = Arc::clone(&console_route);
        thread::spawn(move || accept_loop(listener, shared_scripts, shared_route));
        Ok(Self {
            port,
            scripts,
            console_route,
        })
    }

    pub fn port(&self) -> u16 {
        self.port
    }

    pub fn scripts(&self) -> Vec<Vec<u8>> {
        self.scripts.lock().expect("mock script log").clone()
    }

    pub fn script_count(&self) -> usize {
        self.scripts.lock().expect("mock script log").len()
    }

    /// Poll until the given number of scripts has arrived or the timeout ends.
    pub fn wait_for_scripts(&self, count: usize, timeout: Duration) -> bool {
        let deadline = Instant::now() + timeout;
        loop {
            if self.script_count() >= count {
                return true;
            }
            if Instant::now() >= deadline {
                return false;
            }
            thread::sleep(Duration::from_millis(5));
        }
    }

    /// After each accepted script, dial this console port and push frames.
    pub fn route_console_to(&self, port: u16, frames: Vec<ConsoleFrame>) {
        *self.console_route.lock().expect("mock route") = Some((port, frames));
    }
}

pub fn sample_console_frames() -> Vec<ConsoleFrame> {
    vec![
        ConsoleFrame::new(LEVEL_PRINT, b"mock: script accepted"),
        ConsoleFrame::new(LEVEL_INFO, b"mock: running"),
        ConsoleFrame::new(LEVEL_ERROR, b"mock: simulated runtime error"),
    ]
}

fn accept_loop(
    listener: TcpListener,
    scripts: Arc<Mutex<Vec<Vec<u8>>>>,
    route: ConsoleRoute,
) {
    for stream in listener.incoming() {
        let Ok(stream) = stream else { return };
        let scripts = Arc::clone(&scripts);
        let route = Arc::clone(&route);
        thread::spawn(move || serve_connection(stream, scripts, route));
    }
}

fn serve_connection(
    mut stream: TcpStream,
    scripts: Arc<Mutex<Vec<Vec<u8>>>>,
    route: ConsoleRoute,
) {
    let mut length_bytes = [0u8; 4];
    if stream.read_exact(&mut length_bytes).is_err() {
        return;
    }
    let length = u32::from_be_bytes(length_bytes) as usize;
    if length == 0 || length > MAX_SCRIPT_BYTES {
        return;
    }
    let mut body = vec![0u8; length];
    if stream.read_exact(&mut body).is_err() {
        return;
    }
    scripts.lock().expect("mock script log").push(body);

    let target = route.lock().expect("mock route").clone();
    if let Some((port, frames)) = target {
        if let Ok(mut console_stream) = TcpStream::connect(loopback(port)) {
            for frame in frames {
                let Ok(bytes) = encode_frame(frame.level, &frame.payload) else {
                    break;
                };
                if console_stream.write_all(&bytes).is_err() {
                    break;
                }
            }
            let _ = console_stream.flush();
            let _ = console_stream.shutdown(Shutdown::Write);
        }
    }
}

/// Simulates the module's console writer: connects to the workbench listener
/// and writes frames, including deliberately odd chunking when asked.
pub struct MockConsoleClient {
    stream: TcpStream,
}

impl MockConsoleClient {
    pub fn connect(port: u16) -> io::Result<Self> {
        let stream = TcpStream::connect(loopback(port))?;
        let _ = stream.set_nodelay(true);
        Ok(Self { stream })
    }

    pub fn send_frame(&mut self, frame: &ConsoleFrame) -> io::Result<()> {
        self.send(frame.level, &frame.payload)
    }

    pub fn send(&mut self, level: u8, payload: &[u8]) -> io::Result<()> {
        let bytes = encode_frame(level, payload)
            .map_err(|error| io::Error::new(io::ErrorKind::InvalidInput, error.to_string()))?;
        self.send_raw(&bytes)
    }

    pub fn send_raw(&mut self, bytes: &[u8]) -> io::Result<()> {
        write_all(&mut self.stream, bytes)?;
        self.stream.flush()
    }

    pub fn shutdown(&mut self) -> io::Result<()> {
        self.stream.shutdown(Shutdown::Write)
    }
}
