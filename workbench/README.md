# workbench

Zero-dependency Rust crate (std only) for driving the executor rebuild over
loopback TCP, plus a CLI and a stdio MCP server.

Everything here is local: it binds and dials 127.0.0.1 only. It never launches
Roblox, opens a window or touches the network. Nothing under <archive> is
read, loaded, registered or executed by this crate.

## Layout

```
workbench/
  Cargo.toml            no dependencies, no network needed for cargo
  src/json.rs           strict hand-rolled JSON parser and serializer
  src/protocol.rs       script channel client for 127.0.0.1:1212
  src/console.rs        console frame codec, listener, JSONL, ring buffer
  src/mcp.rs            stdio JSON-RPC 2.0 MCP server
  src/cli.rs            exec, console, status, mcp
  src/mock.rs           test-only mock module and mock console client
  src/main.rs           binary entry point (executor-workbench)
  tests/protocol_it.rs  framing, size caps, reconnect, live loopback frames
  tests/mcp_it.rs       MCP tool round-trips through the mock module
  tests/cli_it.rs       built binary smoke tests over real loopback sockets
```

Build and test (offline, no crates.io access):

```
cd executor-rebuild/workbench
cargo build --offline
cargo test --offline
cargo run --offline -- status
```

Built binary: workbench/target/release/executor-workbench.exe
(debug: workbench/target/debug/executor-workbench.exe).

## Protocol

The framing mirrors module/Utilitys/Communication/Communication.cpp, which is
read-only reference for this crate.

### Script channel, client to 127.0.0.1:1212

The module listens on 1212. One request per connection, then the module closes
the socket:

```
u32 big-endian length | script bytes
```

Rules enforced on both sides:

- length counts script bytes only, not the 4 byte prefix
- length 0 is invalid
- length above 8 MiB (8388608) is invalid
- the client rejects both cases before opening a socket
- the module may drop the connection without a reply; a successful send means
  the bytes were accepted, not that the script finished

### Console channel, module to 127.0.0.1:1213

The module dials the workbench listener and writes frames:

```
u32 big-endian payload_len | u8 level | payload
```

payload_len counts the level byte plus the payload. An empty payload is length
1. The module caps its own payload at 400 KiB; the workbench accepts up to
8 MiB per frame and drops the connection above that. Frames are reassembled
across arbitrary TCP reads, and a clean EOF between frames ends the client.

Level bytes (workbench convention, keep the module in step):

```
0  print
1  warn
2  error
3  info
```

Unknown bytes render as level_N so nothing is silently lost.

### JSONL console output

```
{"seq":1,"level":"print","level_id":0,"message":"hello from luau"}
{"seq":2,"level":"error","level_id":2,"message":"attempt to index nil"}
```

seq is a monotonic counter owned by the consuming process, starting at 1 for
the console CLI and at 0 for the MCP buffer.

## CLI

Binary: executor-workbench (cargo run --offline -- ... during development).

```
executor-workbench exec <file|-> [--json] [--port 1212]
executor-workbench console [--port 1213] [--limit N]
executor-workbench status [--json] [--exec-port 1212] [--console-port 1213]
executor-workbench mcp [--exec-port 1212] [--console-port 1213] [--no-console-listener]
executor-workbench help
```

- exec reads a file, or stdin when the path is -, and sends one script. It
  never reads the console channel, so it is safe to use next to a console
  consumer. --json prints one object: ok, port, bytes, or ok, port, error.
- console blocks, listening on 1213, and prints one JSON object per line.
  --limit N exits after N frames, useful for scripts and tests.
- status probes 1212 with a short connect (the module treats a dropped
  connection as a no-op) and tries to bind 1213 to see whether a consumer is
  already listening. Exit code is 0 even when nothing answers; the JSON says
  what is true.
- mcp serves MCP on stdin/stdout, see below. Diagnostics go to stderr, never
  stdout.

### Example session

1. Real module: inject and let it bind 127.0.0.1:1212. It dials 1213 on the
   first console write.
2. Terminal A starts the consumer:

```
executor-workbench console --port 1213
```

3. Terminal B sends a script:

```
"print('hi')" | executor-workbench exec - --json
{"ok":true,"port":1212,"bytes":11}
```

4. Terminal A prints the module's console output as JSONL, one frame per line.
5. Terminal C checks the ports:

```
executor-workbench status
exec     127.0.0.1:1212  reachable
console  127.0.0.1:1213  in use (a console consumer is listening)
```

## MCP surface

Start it on stdio:

```
executor-workbench mcp --exec-port 1212 --console-port 1213
```

Framing: one complete JSON-RPC 2.0 object per line on stdin, one response
object per line on stdout, UTF-8, LF separated. Content-Length headers are not
used and not accepted. stdout carries protocol traffic only; startup notes and
errors go to stderr. Blank lines are ignored.

Methods:

- initialize: returns protocolVersion 2025-06-18, tools capability,
  serverInfo name executor-workbench, and a short instructions string
- notifications/initialized: accepted, no response
- ping: empty result
- tools/list: three tools
- tools/call: dispatch by name

Tools:

- execute_luau {script: string} sends the script to 127.0.0.1:1212 with the
  same framing as exec and returns a JSON text payload:
  {"ok":true,"bytes":11,"exec_port":1212}. A send failure sets isError true.
- console_tail {limit?: integer 1..1000, since_seq?: integer} returns buffered
  console frames, oldest first:
  {"count":1,"frames":[{"seq":0,"level":"print","level_id":0,"message":"hi"}]}
- runtime_status {} reports name, version, pid, exec port and reachability,
  console port, whether the listener is bound, buffered frame count and the
  last seq.

Errors: -32700 parse error, -32600 invalid request, -32601 unknown method,
-32602 invalid params or unknown tool. Tool-level failures come back as a
normal result with isError true, per MCP conventions.

Example request and response (one line each):

```
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"client","version":"0"}}}
{"jsonrpc":"2.0","id":1,"result":{"protocolVersion":"2025-06-18","capabilities":{"tools":{"listChanged":false}},"serverInfo":{"name":"executor-workbench","version":"0.1.0"},"instructions":"..."}}
```

Registering it with an MCP client is just the command form:

```
executor-workbench mcp --exec-port 1212 --console-port 1213
```

Do not also run the console CLI while MCP owns 1213; the module connects to
whichever listener bound the port first. Start mcp with --no-console-listener
when another process consumes 1213.

## Tests

```
cargo test --offline
```

Coverage:

- script frame layout (u32 BE length plus bytes) and both size-cap rejections
- console frame layout (length includes the level byte), zero length, frame
  above the cap, truncated frames, frames split one byte at a time
- console listener over real loopback sockets, including a second client after
  the first disconnects and reassembly of coalesced frames
- bounded console buffer ordering and since_seq filtering
- exec client reconnect: the listener appears after the first attempts fail
- mock module records the exact script bytes, then pushes console frames to the
  workbench listener
- MCP initialize, tools/list, tools/call round-trip for all three tools over the
  mock module, isError paths, JSON-RPC error codes, line framing through
  run_stdio
- built binary: exec from stdin, console JSONL with --limit, status JSON, MCP
  initialize over a real child process, clean failure exit when 1212 is closed

The mock module in src/mock.rs is test-only. It binds ephemeral loopback ports,
speaks the same framing as the real module, and never touches a game process.
Examples: MockModule::start(), module.route_console_to(port, frames),
MockConsoleClient::connect(port).

## Limits and next steps

- No auth, no TLS, no non-loopback binding. Do not expose these ports.
- 1213 has one consumer: the module dials a single listener. Use console or MCP,
  not both, and check with status.
- exec only confirms the bytes reached the module. Execution results arrive as
  console frames once the module emits them; that wiring is module-side work.
- The level byte mapping is a convention, agreed above; if the module uses
  different bytes, update level_name and this table together.
