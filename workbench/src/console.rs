//! Console stream: the module dials 127.0.0.1:1213 and writes frames.
//!
//! Frame layout on the wire:
//!
//! ```text
//! u32 be payload_len | u8 level | payload
//! ```
//!
//! payload_len counts the level byte plus the payload, so an empty payload
//! still has length 1. The module caps its own payload at 400 KiB; this side
//! accepts up to 8 MiB and then drops the connection on anything larger.

use std::collections::VecDeque;
use std::fmt;
use std::io::{self, Read};
use std::net::{SocketAddr, TcpListener, TcpStream};
use std::sync::{Arc, Mutex};
use std::time::Duration;

use crate::json::Value;
use crate::protocol::loopback;

pub const MAX_FRAME_BYTES: usize = 8 * 1024 * 1024;

pub const LEVEL_PRINT: u8 = 0;
pub const LEVEL_WARN: u8 = 1;
pub const LEVEL_ERROR: u8 = 2;
pub const LEVEL_INFO: u8 = 3;

/// Level names are a workbench convention. The module sends the raw byte; the
/// workbench maps known values and keeps unknown ones visible as level_N.
pub fn level_name(level: u8) -> String {
    match level {
        LEVEL_PRINT => "print".to_string(),
        LEVEL_WARN => "warn".to_string(),
        LEVEL_ERROR => "error".to_string(),
        LEVEL_INFO => "info".to_string(),
        other => format!("level_{other}"),
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ConsoleFrame {
    pub level: u8,
    pub payload: Vec<u8>,
}

impl ConsoleFrame {
    pub fn new(level: u8, payload: impl Into<Vec<u8>>) -> Self {
        Self {
            level,
            payload: payload.into(),
        }
    }

    pub fn text(&self) -> String {
        String::from_utf8_lossy(&self.payload).into_owned()
    }

    pub fn to_json(&self, seq: u64) -> Value {
        Value::object(vec![
            ("seq", Value::number(seq as f64)),
            ("level", Value::string(level_name(self.level))),
            ("level_id", Value::number(self.level as f64)),
            ("message", Value::string(self.text())),
        ])
    }

    /// One JSON object plus a newline, for the console CLI's JSONL output.
    pub fn to_jsonl(&self, seq: u64) -> String {
        format!("{}\n", self.to_json(seq))
    }
}

#[derive(Debug)]
pub enum ConsoleError {
    Io(io::Error),
    EmptyFrame,
    FrameTooLarge { size: usize, limit: usize },
    Truncated,
}

impl fmt::Display for ConsoleError {
    fn fmt(&self, out: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            ConsoleError::Io(source) => write!(out, "console io: {source}"),
            ConsoleError::EmptyFrame => write!(out, "console frame has length 0"),
            ConsoleError::FrameTooLarge { size, limit } => {
                write!(out, "console frame is {size} bytes, the cap is {limit} bytes")
            }
            ConsoleError::Truncated => write!(out, "console stream ended mid-frame"),
        }
    }
}

impl std::error::Error for ConsoleError {
    fn source(&self) -> Option<&(dyn std::error::Error + 'static)> {
        match self {
            ConsoleError::Io(source) => Some(source),
            _ => None,
        }
    }
}

impl From<io::Error> for ConsoleError {
    fn from(source: io::Error) -> Self {
        ConsoleError::Io(source)
    }
}

/// Encode one console frame, as the module does before writing it.
pub fn encode_frame(level: u8, payload: &[u8]) -> Result<Vec<u8>, ConsoleError> {
    if payload.is_empty() {
        return Err(ConsoleError::EmptyFrame);
    }
    if payload.len() > MAX_FRAME_BYTES {
        return Err(ConsoleError::FrameTooLarge {
            size: payload.len(),
            limit: MAX_FRAME_BYTES,
        });
    }
    let payload_len = (payload.len() + 1) as u32;
    let mut frame = Vec::with_capacity(4 + payload_len as usize);
    frame.extend_from_slice(&payload_len.to_be_bytes());
    frame.push(level);
    frame.extend_from_slice(payload);
    Ok(frame)
}

/// Reads length-prefixed console frames from any byte stream and reassembles
/// frames split across reads.
pub struct FrameReader<R: Read> {
    inner: R,
}

impl<R: Read> FrameReader<R> {
    pub fn new(inner: R) -> Self {
        Self { inner }
    }

    pub fn into_inner(self) -> R {
        self.inner
    }

    /// Returns Ok(None) on a clean end of stream between frames.
    pub fn read_frame(&mut self) -> Result<Option<ConsoleFrame>, ConsoleError> {
        let Some(length_bytes) = read_len_prefix(&mut self.inner)? else {
            return Ok(None);
        };
        let payload_len = u32::from_be_bytes(length_bytes) as usize;
        if payload_len == 0 {
            return Err(ConsoleError::EmptyFrame);
        }
        if payload_len > MAX_FRAME_BYTES {
            return Err(ConsoleError::FrameTooLarge {
                size: payload_len,
                limit: MAX_FRAME_BYTES,
            });
        }
        let mut body = vec![0u8; payload_len];
        read_exact_bytes(&mut self.inner, &mut body)?;
        let level = body[0];
        let payload = body[1..].to_vec();
        Ok(Some(ConsoleFrame { level, payload }))
    }
}

fn read_len_prefix<R: Read>(reader: &mut R) -> Result<Option<[u8; 4]>, ConsoleError> {
    let mut buffer = [0u8; 4];
    let mut filled = 0;
    while filled < 4 {
        match reader.read(&mut buffer[filled..]) {
            Ok(0) => {
                if filled == 0 {
                    return Ok(None);
                }
                return Err(ConsoleError::Truncated);
            }
            Ok(read) => filled += read,
            Err(error) if error.kind() == io::ErrorKind::Interrupted => continue,
            Err(error) => return Err(ConsoleError::Io(error)),
        }
    }
    Ok(Some(buffer))
}

fn read_exact_bytes<R: Read>(reader: &mut R, buffer: &mut [u8]) -> Result<(), ConsoleError> {
    let mut filled = 0;
    while filled < buffer.len() {
        match reader.read(&mut buffer[filled..]) {
            Ok(0) => return Err(ConsoleError::Truncated),
            Ok(read) => filled += read,
            Err(error) if error.kind() == io::ErrorKind::Interrupted => continue,
            Err(error) => return Err(ConsoleError::Io(error)),
        }
    }
    Ok(())
}

/// Listener for the module's console stream.
pub struct ConsoleListener {
    listener: TcpListener,
}

impl ConsoleListener {
    pub fn bind(port: u16) -> io::Result<Self> {
        let listener = TcpListener::bind(loopback(port))?;
        Ok(Self { listener })
    }

    pub fn port(&self) -> io::Result<u16> {
        self.listener.local_addr().map(|addr| addr.port())
    }

    pub fn accept(&self) -> io::Result<ConsoleClient> {
        let (stream, peer) = self.listener.accept()?;
        let _ = stream.set_nodelay(true);
        Ok(ConsoleClient::new(stream, peer))
    }
}

pub struct ConsoleClient {
    reader: FrameReader<TcpStream>,
    peer: SocketAddr,
}

impl ConsoleClient {
    fn new(stream: TcpStream, peer: SocketAddr) -> Self {
        Self {
            reader: FrameReader::new(stream),
            peer,
        }
    }

    pub fn peer(&self) -> SocketAddr {
        self.peer
    }

    pub fn read_frame(&mut self) -> Result<Option<ConsoleFrame>, ConsoleError> {
        self.reader.read_frame()
    }
}

/// Bounded, ordered frame buffer shared by the MCP server and its listener.
#[derive(Clone)]
pub struct ConsoleBuffer {
    state: Arc<Mutex<BufferState>>,
    capacity: usize,
}

struct BufferState {
    frames: VecDeque<(u64, ConsoleFrame)>,
    next_seq: u64,
}

impl ConsoleBuffer {
    pub fn new(capacity: usize) -> Self {
        Self {
            state: Arc::new(Mutex::new(BufferState {
                frames: VecDeque::new(),
                next_seq: 0,
            })),
            capacity: capacity.max(1),
        }
    }

    pub fn push(&self, frame: ConsoleFrame) -> u64 {
        let mut state = self.state.lock().expect("console buffer lock");
        let seq = state.next_seq;
        state.next_seq += 1;
        state.frames.push_back((seq, frame));
        while state.frames.len() > self.capacity {
            state.frames.pop_front();
        }
        seq
    }

    pub fn len(&self) -> usize {
        self.state.lock().expect("console buffer lock").frames.len()
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    pub fn last_seq(&self) -> Option<u64> {
        let state = self.state.lock().expect("console buffer lock");
        state.frames.back().map(|(seq, _)| *seq)
    }

    pub fn tail(&self, limit: usize) -> Vec<(u64, ConsoleFrame)> {
        let state = self.state.lock().expect("console buffer lock");
        let skip = state.frames.len().saturating_sub(limit);
        state.frames.iter().skip(skip).cloned().collect()
    }

    /// Frames newer than since_seq, newest limit of them.
    pub fn tail_since(&self, limit: usize, since_seq: u64) -> Vec<(u64, ConsoleFrame)> {
        let state = self.state.lock().expect("console buffer lock");
        let filtered: Vec<(u64, ConsoleFrame)> = state
            .frames
            .iter()
            .filter(|(seq, _)| *seq > since_seq)
            .cloned()
            .collect();
        let skip = filtered.len().saturating_sub(limit);
        filtered.into_iter().skip(skip).collect()
    }
}

impl Default for ConsoleBuffer {
    fn default() -> Self {
        Self::new(2048)
    }
}

/// Accept loop for one console listener. Runs until the process exits or the
/// listener itself fails; each client is pumped on its own thread.
pub fn run_listener(listener: ConsoleListener, buffer: ConsoleBuffer) -> io::Result<()> {
    loop {
        match listener.accept() {
            Ok(client) => {
                let buffer = buffer.clone();
                std::thread::spawn(move || pump_client(client, buffer));
            }
            Err(error) => {
                // A refused or aborted accept must not kill the listener.
                if error.kind() == io::ErrorKind::Interrupted {
                    continue;
                }
                std::thread::sleep(Duration::from_millis(20));
            }
        }
    }
}

fn pump_client(mut client: ConsoleClient, buffer: ConsoleBuffer) {
    loop {
        match client.read_frame() {
            Ok(Some(frame)) => {
                buffer.push(frame);
            }
            Ok(None) => return,
            Err(_) => return,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Cursor;

    #[test]
    fn encodes_level_byte_inside_the_length() {
        let frame = encode_frame(LEVEL_WARN, b"hi").expect("frame");
        assert_eq!(&frame[..4], &3u32.to_be_bytes());
        assert_eq!(frame[4], LEVEL_WARN);
        assert_eq!(&frame[5..], b"hi");
    }

    #[test]
    fn decodes_coalesced_and_split_frames() {
        let mut bytes = Vec::new();
        bytes.extend_from_slice(&encode_frame(LEVEL_PRINT, b"one").expect("one"));
        bytes.extend_from_slice(&encode_frame(LEVEL_ERROR, b"two").expect("two"));

        let mut reader = FrameReader::new(Cursor::new(bytes.clone()));
        assert_eq!(reader.read_frame().expect("first").expect("frame").text(), "one");
        assert_eq!(reader.read_frame().expect("second").expect("frame").text(), "two");
        assert!(reader.read_frame().expect("eof").is_none());

        struct Trickle {
            data: Vec<u8>,
            pos: usize,
        }
        impl Read for Trickle {
            fn read(&mut self, buffer: &mut [u8]) -> io::Result<usize> {
                if self.pos >= self.data.len() || buffer.is_empty() {
                    return Ok(0);
                }
                buffer[0] = self.data[self.pos];
                self.pos += 1;
                Ok(1)
            }
        }
        let mut trickle = FrameReader::new(Trickle { data: bytes, pos: 0 });
        assert_eq!(trickle.read_frame().expect("first").expect("frame").text(), "one");
        assert_eq!(trickle.read_frame().expect("second").expect("frame").text(), "two");
    }

    #[test]
    fn rejects_zero_length_and_truncated_frames() {
        let mut zero = FrameReader::new(Cursor::new(vec![0u8, 0, 0, 0]));
        assert!(matches!(zero.read_frame(), Err(ConsoleError::EmptyFrame)));

        let mut truncated = FrameReader::new(Cursor::new(vec![0u8, 0, 0, 5, 0, b'a']));
        assert!(matches!(truncated.read_frame(), Err(ConsoleError::Truncated)));

        let mut oversized = FrameReader::new(Cursor::new(
            ((MAX_FRAME_BYTES + 1) as u32).to_be_bytes().to_vec(),
        ));
        assert!(matches!(
            oversized.read_frame(),
            Err(ConsoleError::FrameTooLarge { .. })
        ));
    }

    #[test]
    fn buffer_is_ordered_and_bounded() {
        let buffer = ConsoleBuffer::new(3);
        for index in 0..5u8 {
            buffer.push(ConsoleFrame::new(LEVEL_PRINT, vec![b'0' + index]));
        }
        assert_eq!(buffer.len(), 3);
        assert_eq!(buffer.last_seq(), Some(4));
        let tail = buffer.tail(2);
        assert_eq!(tail.len(), 2);
        assert_eq!(tail[0].0, 3);
        assert_eq!(tail[1].0, 4);
        let since = buffer.tail_since(10, 3);
        assert_eq!(since.len(), 1);
        assert_eq!(since[0].0, 4);
    }
}
