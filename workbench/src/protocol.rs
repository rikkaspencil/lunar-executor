//! Wire format for the module's script channel.
//!
//! The module listens on 127.0.0.1:1212 and reads exactly one request per
//! connection:
//!
//! ```text
//! u32 be length | script bytes
//! ```
//!
//! A zero length or anything above 8 MiB is rejected by the module, which
//! simply closes the connection. This client never sends such a frame.

use std::fmt;
use std::io::{self, Write};
use std::net::{IpAddr, Ipv4Addr, Shutdown, SocketAddr, TcpStream};
use std::time::Duration;

pub const DEFAULT_EXEC_PORT: u16 = 1212;
pub const DEFAULT_CONSOLE_PORT: u16 = 1213;
pub const MAX_SCRIPT_BYTES: usize = 8 * 1024 * 1024;

pub fn loopback(port: u16) -> SocketAddr {
    SocketAddr::new(IpAddr::V4(Ipv4Addr::LOCALHOST), port)
}

#[derive(Debug)]
pub enum ExecError {
    EmptyScript,
    ScriptTooLarge { size: usize, limit: usize },
    Connect { addr: SocketAddr, source: io::Error },
    Io(io::Error),
}

impl fmt::Display for ExecError {
    fn fmt(&self, out: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            ExecError::EmptyScript => write!(out, "script is empty"),
            ExecError::ScriptTooLarge { size, limit } => {
                write!(out, "script is {size} bytes, the cap is {limit} bytes")
            }
            ExecError::Connect { addr, source } => write!(out, "connect {addr}: {source}"),
            ExecError::Io(source) => write!(out, "socket io: {source}"),
        }
    }
}

impl std::error::Error for ExecError {
    fn source(&self) -> Option<&(dyn std::error::Error + 'static)> {
        match self {
            ExecError::Connect { source, .. } => Some(source),
            ExecError::Io(source) => Some(source),
            _ => None,
        }
    }
}

impl From<io::Error> for ExecError {
    fn from(source: io::Error) -> Self {
        ExecError::Io(source)
    }
}

/// Encode one request frame: u32 big-endian length, then the script bytes.
pub fn encode_script_frame(script: &[u8]) -> Result<Vec<u8>, ExecError> {
    if script.is_empty() {
        return Err(ExecError::EmptyScript);
    }
    if script.len() > MAX_SCRIPT_BYTES {
        return Err(ExecError::ScriptTooLarge {
            size: script.len(),
            limit: MAX_SCRIPT_BYTES,
        });
    }
    let mut frame = Vec::with_capacity(4 + script.len());
    frame.extend_from_slice(&(script.len() as u32).to_be_bytes());
    frame.extend_from_slice(script);
    Ok(frame)
}

/// Write the whole buffer, retrying short writes and ignoring EINTR.
pub fn write_all<W: Write>(writer: &mut W, data: &[u8]) -> io::Result<()> {
    let mut offset = 0;
    while offset < data.len() {
        match writer.write(&data[offset..]) {
            Ok(0) => {
                return Err(io::Error::new(
                    io::ErrorKind::WriteZero,
                    "socket accepted zero bytes",
                ))
            }
            Ok(written) => offset += written,
            Err(error) if error.kind() == io::ErrorKind::Interrupted => continue,
            Err(error) => return Err(error),
        }
    }
    Ok(())
}

/// Client for the module's 1212 listener. Each call opens a fresh connection,
/// matching the module (it closes the socket after one script).
///
/// The attempt count drives reconnect behaviour: the client retries the whole
/// connect plus write cycle, so a module that is still starting up or a stale
/// listener does not need a manual retry from the CLI.
#[derive(Clone, Debug)]
pub struct ExecClient {
    addr: SocketAddr,
    attempts: u32,
    retry_delay: Duration,
    timeout: Option<Duration>,
}

impl ExecClient {
    pub fn new(port: u16) -> Self {
        Self::with_retry(port, 5, Duration::from_millis(150))
    }

    pub fn with_retry(port: u16, attempts: u32, retry_delay: Duration) -> Self {
        Self {
            addr: loopback(port),
            attempts: attempts.max(1),
            retry_delay,
            timeout: None,
        }
    }

    pub fn with_timeout(mut self, timeout: Duration) -> Self {
        self.timeout = Some(timeout);
        self
    }

    pub fn addr(&self) -> SocketAddr {
        self.addr
    }

    pub fn port(&self) -> u16 {
        self.addr.port()
    }

    /// Send one script. Returns the number of script bytes sent.
    pub fn send_script(&self, script: &[u8]) -> Result<usize, ExecError> {
        let frame = encode_script_frame(script)?;
        let mut last_error = None;
        for attempt in 0..self.attempts {
            if attempt > 0 {
                std::thread::sleep(self.retry_delay);
            }
            match self.try_send(&frame) {
                Ok(()) => return Ok(script.len()),
                Err(error) => last_error = Some(error),
            }
        }
        Err(last_error.expect("at least one attempt runs"))
    }

    fn try_send(&self, frame: &[u8]) -> Result<(), ExecError> {
        let mut stream = self.connect()?;
        write_all(&mut stream, frame)?;
        let _ = stream.flush();
        let _ = stream.shutdown(Shutdown::Write);
        Ok(())
    }

    fn connect(&self) -> Result<TcpStream, ExecError> {
        let stream = match self.timeout {
            Some(timeout) => TcpStream::connect_timeout(&self.addr, timeout),
            None => TcpStream::connect(self.addr),
        }
        .map_err(|source| ExecError::Connect {
            addr: self.addr,
            source,
        })?;
        let _ = stream.set_nodelay(true);
        Ok(stream)
    }
}

/// Cheap reachability probe: connect and immediately drop. Only used by the
/// status command and the runtime_status MCP tool.
pub fn probe_exec(port: u16, timeout: Duration) -> bool {
    TcpStream::connect_timeout(&loopback(port), timeout).is_ok()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn frame_is_big_endian_length_then_bytes() {
        let frame = encode_script_frame(b"return 1").expect("frame");
        assert_eq!(&frame[..4], &8u32.to_be_bytes());
        assert_eq!(&frame[4..], b"return 1");
    }

    #[test]
    fn rejects_empty_and_oversized_scripts() {
        assert!(matches!(encode_script_frame(b""), Err(ExecError::EmptyScript)));
        let oversized = vec![b'a'; MAX_SCRIPT_BYTES + 1];
        match encode_script_frame(&oversized) {
            Err(ExecError::ScriptTooLarge { size, limit }) => {
                assert_eq!(size, MAX_SCRIPT_BYTES + 1);
                assert_eq!(limit, MAX_SCRIPT_BYTES);
            }
            other => panic!("expected ScriptTooLarge, got {other:?}"),
        }
        let exact = vec![b'a'; MAX_SCRIPT_BYTES];
        assert_eq!(
            encode_script_frame(&exact).expect("at cap").len(),
            4 + MAX_SCRIPT_BYTES
        );
    }
}
