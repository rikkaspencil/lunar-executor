//! Integration tests for the loopback framing and the mock module.
//!
//! Everything runs on ephemeral loopback ports. No Roblox, no real module.

use std::io::Cursor;
use std::net::TcpListener;
use std::thread;
use std::time::{Duration, Instant};

use workbench::console::{
    encode_frame, ConsoleListener, FrameReader, LEVEL_ERROR, LEVEL_INFO, LEVEL_PRINT, MAX_FRAME_BYTES,
};
use workbench::mock::{sample_console_frames, MockConsoleClient, MockModule};
use workbench::protocol::{ExecClient, ExecError, MAX_SCRIPT_BYTES};

fn free_port() -> u16 {
    let listener = TcpListener::bind("127.0.0.1:0").expect("bind ephemeral");
    listener.local_addr().expect("local addr").port()
}

#[test]
fn frames_round_trip_through_a_reader_with_embedded_nul() {
    let frame = encode_frame(LEVEL_ERROR, b"a\0b\tc").expect("frame");
    let mut reader = FrameReader::new(Cursor::new(frame));
    let decoded = reader.read_frame().expect("read").expect("frame");
    assert_eq!(decoded.level, LEVEL_ERROR);
    assert_eq!(decoded.payload, b"a\0b\tc");
    assert_eq!(decoded.to_json(7).get("level").and_then(|value| value.as_str()), Some("error"));
}

#[test]
fn console_listener_receives_live_frames_from_a_mock_client() {
    let listener = ConsoleListener::bind(0).expect("listen");
    let port = listener.port().expect("port");
    let reader = thread::spawn(move || {
        let mut client = listener.accept().expect("accept");
        let mut frames = Vec::new();
        for _ in 0..3 {
            frames.push(client.read_frame().expect("read").expect("frame"));
        }
        frames
    });

    let mut mock = MockConsoleClient::connect(port).expect("connect");
    for frame in sample_console_frames() {
        mock.send_frame(&frame).expect("send");
    }
    let frames = reader.join().expect("reader thread");
    assert_eq!(frames.len(), 3);
    assert_eq!(frames[0].level, LEVEL_PRINT);
    assert_eq!(frames[1].level, LEVEL_INFO);
    assert_eq!(frames[2].text(), "mock: simulated runtime error");
}

#[test]
fn console_listener_accepts_a_new_client_after_a_disconnect() {
    let listener = ConsoleListener::bind(0).expect("listen");
    let port = listener.port().expect("port");
    let reader = thread::spawn(move || {
        let mut collected = Vec::new();
        for _ in 0..2 {
            let mut client = listener.accept().expect("accept");
            let mut received = 0;
            loop {
                match client.read_frame() {
                    Ok(Some(frame)) => {
                        received += 1;
                        collected.push(frame);
                    }
                    Ok(None) => break,
                    Err(error) => panic!("frame error: {error}"),
                }
            }
            assert_eq!(received, 1, "each client sends one frame");
        }
        collected
    });

    let mut first = MockConsoleClient::connect(port).expect("first");
    first.send(LEVEL_PRINT, b"first").expect("send first");
    drop(first);

    let mut second = MockConsoleClient::connect(port).expect("second");
    second.send(LEVEL_INFO, b"second").expect("send second");
    drop(second);

    let frames = reader.join().expect("reader thread");
    assert_eq!(frames.len(), 2);
    assert_eq!(frames[0].text(), "first");
    assert_eq!(frames[1].text(), "second");
}

#[test]
fn exec_client_delivers_the_exact_script() {
    let module = MockModule::start().expect("mock module");
    let client = ExecClient::new(module.port());
    let script: Vec<u8> = (0u8..=255).chain(b"local x = 1".iter().copied()).collect();
    let sent = client.send_script(&script).expect("send");
    assert_eq!(sent, script.len());
    assert!(
        module.wait_for_scripts(1, Duration::from_secs(2)),
        "mock module did not receive the script"
    );
    assert_eq!(module.scripts(), vec![script]);
}

#[test]
fn exec_client_rejects_oversized_scripts_without_opening_a_socket() {
    let module = MockModule::start().expect("mock module");
    let client = ExecClient::new(module.port());
    let oversized = vec![b'x'; MAX_SCRIPT_BYTES + 1];
    match client.send_script(&oversized) {
        Err(ExecError::ScriptTooLarge { size, limit }) => {
            assert_eq!(size, MAX_SCRIPT_BYTES + 1);
            assert_eq!(limit, MAX_SCRIPT_BYTES);
        }
        other => panic!("expected ScriptTooLarge, got {other:?}"),
    }
    thread::sleep(Duration::from_millis(50));
    assert_eq!(module.script_count(), 0);
}

#[test]
fn exec_client_reconnects_until_the_module_listener_appears() {
    let port = free_port();
    let client = ExecClient::with_retry(port, 40, Duration::from_millis(25))
        .with_timeout(Duration::from_millis(200));
    let module = thread::spawn(move || {
        thread::sleep(Duration::from_millis(200));
        MockModule::start_on(port).expect("mock module on fixed port")
    });
    let sent = client.send_script(b"return 'late'").expect("send after reconnect");
    assert_eq!(sent, 13);
    let module = module.join().expect("module thread");
    assert!(module.wait_for_scripts(1, Duration::from_secs(2)));
    assert_eq!(module.scripts(), vec![b"return 'late'".to_vec()]);
}

#[test]
fn frame_length_prefix_is_rejected_above_the_cap() {
    let oversized_len = ((MAX_FRAME_BYTES + 1) as u32).to_be_bytes();
    let mut reader = FrameReader::new(Cursor::new(oversized_len.to_vec()));
    match reader.read_frame() {
        Err(workbench::console::ConsoleError::FrameTooLarge { size, .. }) => {
            assert_eq!(size, MAX_FRAME_BYTES + 1)
        }
        other => panic!("expected FrameTooLarge, got {other:?}"),
    }
}

#[test]
fn console_buffer_keeps_sequence_order_for_late_consumers() {
    let listener = ConsoleListener::bind(0).expect("listen");
    let port = listener.port().expect("port");
    let buffer = workbench::console::ConsoleBuffer::new(8);
    let shared = buffer.clone();
    thread::spawn(move || {
        let mut client = listener.accept().expect("accept");
        for index in 0..4u8 {
            let frame = client.read_frame().expect("read").expect("frame");
            shared.push(frame);
            let _ = index;
        }
    });
    let mut mock = MockConsoleClient::connect(port).expect("connect");
    for index in 0..4u8 {
        mock.send(LEVEL_PRINT, format!("line {index}").as_bytes())
            .expect("send");
    }
    let deadline = Instant::now() + Duration::from_secs(2);
    while buffer.len() < 4 {
        assert!(Instant::now() < deadline, "frames did not arrive");
        thread::sleep(Duration::from_millis(5));
    }
    let tail = buffer.tail(4);
    for (offset, (seq, frame)) in tail.iter().enumerate() {
        assert_eq!(*seq, offset as u64);
        assert_eq!(frame.text(), format!("line {offset}"));
    }
}
