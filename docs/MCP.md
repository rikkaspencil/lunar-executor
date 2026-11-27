# executor-workbench MCP server

Status: verified against the built binary on 2026-11-26. Everything here is local;
nothing launches Roblox, opens a window or leaves 127.0.0.1.

This document covers the stdio MCP server in the workbench crate: what it speaks, what
tools it exposes, how to register it in DeepSeek Harness (DSH), and a real captured
handshake transcript. Registration lives in the DSH profile patch layer; this task does
not edit that file.

## 1. What the server is

- Binary: `executor-workbench.exe` (Rust, std only, no third-party crates).
- Transport: MCP over stdio, JSON-RPC 2.0, one complete JSON object per line. No
  Content-Length headers (this differs from LSP-style framing).
- Two loopback TCP roles run inside the same process:
  - exec client: dials 127.0.0.1:1212 and writes one script frame
    (u32 big-endian length, then Luau source). One request per connection; the module
    closes the socket after reading it.
  - console listener: binds 127.0.0.1:1213, accepts the module's console stream
    (u32 big-endian payload length, u8 level, then payload) and buffers frames for
    `console_tail`.
- No auth, no TLS, no non-loopback bind. The MCP server never launches a game process
  and never reads saved game data; it only moves bytes between stdio and those sockets.

## 2. Build artifact and command form

Release binary (verified present, 339,456 bytes):

    <home>\Documents\<harness>\<workspace>\executor-rebuild\workbench\target\release\executor-workbench.exe

SHA256: ``537345C6EDAC8E92466BA321F38B74E8C16DFAFAE976D1DE1D04DA1B0A4C8FDD``

Debug binary for development (496,640 bytes):
`workbench\target\debug\executor-workbench.exe`. Build with
`cd workbench; cargo build --offline`.

The command an MCP client must spawn (absolute path, `mcp` subcommand, explicit ports):

    "<home>\Documents\<harness>\<workspace>\executor-rebuild\workbench\target\release\executor-workbench.exe" mcp --exec-port 1212 --console-port 1213

Flags accepted by the `mcp` subcommand:

| flag | meaning |
|---|---|
| `--exec-port N` | port the tool dials for `execute_luau` (default 1212) |
| `--console-port N` | port the console listener tries to bind (default 1213) |
| `--no-console-listener` | do not bind 1213; `console_tail` then only shows frames from a buffer nothing fills |

Behaviour details that matter for registration:

- The server prints one startup line to stderr, never to stdout:
  `mcp: stdio JSON-RPC 2.0, one JSON object per line; exec 127.0.0.1:1212; console listener bound on 127.0.0.1:1213`
- If 1213 is already bound by another consumer, the server still starts. The startup line
  says `console listener unavailable on 127.0.0.1:1213` and `runtime_status` reports
  `listener_bound: false`. This is not a fatal error. Verified on 2026-11-26 by holding
  1213 with a plain TcpListener first.
- Positional arguments are rejected: `error: mcp takes no positional arguments` and exit 1.
- Clean EOF on stdin (client closes the pipe) ends the loop and exits 0.
- Exit codes: 0 clean; 1 for a runtime error or a bad flag (prefixed `or error: ` on stderr);
  2 only for an unknown or missing top-level command.
- MCP server name and version come from the crate: `executor-workbench` 0.1.0. There is no
  PE version resource on the exe, `(Get-Item ...).VersionInfo.FileVersion` is empty, so
  read the version from `initialize` or `runtime_status`.

## 3. Framing rules

- stdin: one complete JSON object per line, UTF-8, LF terminated. Blank lines and lines
  that are only whitespace are skipped. EOF ends the session.
- stdout: exactly one response object per line plus LF, flushed after each response.
  Nothing else is ever written to stdout.
- stderr: startup banner and fatal errors only.
- A request without `id` is a notification and produces no response (for example
  `notifications/initialized`).
- `id` is echoed verbatim, including string or numeric ids; a parse failure responds with
  `"id":null`.
- Unknown JSON members are ignored by the parser. There is no per-request size cap on a
  line, but `execute_luau` rejects scripts over 8 MiB at the socket encoder.

## 4. Methods

| method | response |
|---|---|
| `initialize` | protocolVersion `2025-06-18`, capabilities.tools.listChanged false, serverInfo, instructions |
| `notifications/initialized` | none (notification) |
| `ping` | `{}` |
| `tools/list` | `{"tools":[...]}` with the three tools below |
| `tools/call` | tool result envelope, or a protocol error |

Anything else returns JSON-RPC error -32601 `method not found: <method>`.

Exact `initialize` result as captured:

    {"protocolVersion":"2025-06-18","capabilities":{"tools":{"listChanged":false}},"serverInfo":{"name":"executor-workbench","version":"0.1.0"},"instructions":"Loopback workbench for the executor rebuild. execute_luau sends Luau source to the module on 127.0.0.1:1212; console_tail reads frames buffered from 127.0.0.1:1213; runtime_status reports ports and buffering. One JSON object per line on stdio."}

The server ignores the client's `protocolVersion`; it always answers with
`2025-06-18`.

## 5. tools/list schema

Three tools, all `additionalProperties: false`. Only `execute_luau` carries a
`required` array; the other two omit the key entirely rather than sending an empty list.

| tool | arguments | returns |
|---|---|---|
| `execute_luau` | `script`: string, required, 1 byte to 8 MiB | text payload `{"ok":true,"bytes":N,"exec_port":1212}` |
| `console_tail` | `limit`: integer 1..1000, default 50; `since_seq`: integer >= 0; both optional | text payload `{"count":N,"frames":[...]}` |
| `runtime_status` | none (`properties: {}`) | text payload with name, version, pid, exec {port, reachable}, console {port, listener_bound, buffered_frames, last_seq} |

Exact `tools/list` result as captured (single line in the real stream; wrapped here for
reading only):

    {"tools":[
      {"name":"execute_luau",
       "description":"Send one Luau script to the module's 1212 listener. Returns the byte count taken by the socket; execution is asynchronous.",
       "inputSchema":{"type":"object","additionalProperties":false,
         "properties":{"script":{"type":"string","description":"Luau source, 1 byte to 8 MiB."}},
         "required":["script"]}},
      {"name":"console_tail",
       "description":"Return buffered console frames as JSON, oldest first.",
       "inputSchema":{"type":"object","additionalProperties":false,
         "properties":{"limit":{"type":"integer","minimum":1,"maximum":1000,"default":50},
                       "since_seq":{"type":"integer","minimum":0}}}},
      {"name":"runtime_status",
       "description":"Report workbench ports, whether the 1212 listener answers, and how many console frames are buffered.",
       "inputSchema":{"type":"object","additionalProperties":false,"properties":{}}}
    ]}

Note: the implementation does not enforce the schema. `inputSchema` is descriptive only;
`tools/call` reads the fields it needs and ignores unknown arguments. Do not rely on the
server rejecting extra keys.

### Tool result envelope

Success and failure both use the MCP tool result shape, so tool failures are not JSON-RPC
errors:

    {"content":[{"type":"text","text":"<payload>"}],"isError":false}
    {"content":[{"type":"text","text":"<message>"}],"isError":true}

For all three tools the `text` is a JSON document encoded as a string (a model has to
parse the inner JSON). `execute_luau` failures return a plain message such as
`execute_luau failed: <socket error>` with `isError: true`.

### Protocol error codes

| code | when |
|---|---|
| -32700 | line is not valid JSON (`parse error: ...`) |
| -32600 | line is JSON but not an object, `jsonrpc` is not `"2.0"`, or `method` is missing |
| -32601 | method not found |
| -32602 | `tools/call` params missing or not an object, missing tool name, `arguments` not an object, or unknown tool name |

## 6. Captured transcript

Captured 2026-11-26 on this machine with the release binary, no module attached
(nothing listening on 1212), stdin fed from a process redirect, stdout and stderr
captured separately. Command:

    executor-workbench.exe mcp --exec-port 1212 --console-port 1213

Input, one JSON object per line (10 lines):

    {"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"handshake-capture","version":"0"}}}
    {"jsonrpc":"2.0","method":"notifications/initialized"}
    {"jsonrpc":"2.0","id":2,"method":"ping"}
    {"jsonrpc":"2.0","id":3,"method":"tools/list"}
    {"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"runtime_status","arguments":{}}}
    {"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"console_tail","arguments":{"limit":5}}}
    {"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"execute_luau","arguments":{"script":"print(1)"}}}
    {"jsonrpc":"2.0","id":7,"method":"does/not/exist"}
    {"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"nope","arguments":{}}}
    {nope

stdout, verbatim (9 response lines; the notification produced none):

    {"jsonrpc":"2.0","id":1,"result":{"protocolVersion":"2025-06-18","capabilities":{"tools":{"listChanged":false}},"serverInfo":{"name":"executor-workbench","version":"0.1.0"},"instructions":"Loopback workbench for the executor rebuild. execute_luau sends Luau source to the module on 127.0.0.1:1212; console_tail reads frames buffered from 127.0.0.1:1213; runtime_status reports ports and buffering. One JSON object per line on stdio."}}
    {"jsonrpc":"2.0","id":2,"result":{}}
    {"jsonrpc":"2.0","id":3,"result":{"tools":[{"name":"execute_luau","description":"Send one Luau script to the module's 1212 listener. Returns the byte count taken by the socket; execution is asynchronous.","inputSchema":{"type":"object","additionalProperties":false,"properties":{"script":{"type":"string","description":"Luau source, 1 byte to 8 MiB."}},"required":["script"]}},{"name":"console_tail","description":"Return buffered console frames as JSON, oldest first.","inputSchema":{"type":"object","additionalProperties":false,"properties":{"limit":{"type":"integer","minimum":1,"maximum":1000,"default":50},"since_seq":{"type":"integer","minimum":0}}}},{"name":"runtime_status","description":"Report workbench ports, whether the 1212 listener answers, and how many console frames are buffered.","inputSchema":{"type":"object","additionalProperties":false,"properties":{}}}]}}
    {"jsonrpc":"2.0","id":4,"result":{"content":[{"type":"text","text":"{\"name\":\"executor-workbench\",\"version\":\"0.1.0\",\"pid\":52340,\"exec\":{\"port\":1212,\"reachable\":false},\"console\":{\"port\":1213,\"listener_bound\":true,\"buffered_frames\":0,\"last_seq\":null}}"}],"isError":false}}
    {"jsonrpc":"2.0","id":5,"result":{"content":[{"type":"text","text":"{\"count\":0,\"frames\":[]}"}],"isError":false}}
    {"jsonrpc":"2.0","id":6,"result":{"content":[{"type":"text","text":"execute_luau failed: connect 127.0.0.1:1212: No connection could be made because the target machine actively refused it. (os error 10061)"}],"isError":true}}
    {"jsonrpc":"2.0","id":7,"error":{"code":-32601,"message":"method not found: does/not/exist"}}
    {"jsonrpc":"2.0","id":8,"error":{"code":-32602,"message":"unknown tool: nope"}}
    {"jsonrpc":"2.0","id":null,"error":{"code":-32700,"message":"parse error: expected a string key in object at byte 1"}}

stderr, verbatim:

    mcp: stdio JSON-RPC 2.0, one JSON object per line; exec 127.0.0.1:1212; console listener bound on 127.0.0.1:1213

Exit code: 0. The `pid` inside the id 4 payload is the workbench process id; it changes on
every run, everything else in the transcript is stable.

Reading of the transcript:

- `id` 4 shows the expected no-module state: `exec.reachable false`, console listener
  bound, empty buffer, `last_seq null`.
- `id` 5 returns an empty frame list because no module has connected to 1213 yet.
- `id` 6 is a tool-level failure, not a protocol error, because nothing listens on 1212.
  After a real injection, the same call returns `ok true` and a byte count; the script's
  output then arrives through `console_tail`, not through the tool result.
- `id` 8 shows that tool dispatch happens before argument checking: an unknown tool name
  is -32602, while an unknown argument to a known tool is ignored.

### Reproduce it

Simplest form, PowerShell 5.1, no temp files (stderr banner appears inline after the
responses because both streams share the console):

    $exe = "<home>\Documents\<harness>\<workspace>\executor-rebuild\workbench\target\release\executor-workbench.exe"
    @(
      '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}',
      '{"jsonrpc":"2.0","id":2,"method":"tools/list"}'
    ) | & $exe mcp --exec-port 1212 --console-port 1213

For a clean split of stdout and stderr (what produced the transcript above), use
`System.Diagnostics.ProcessStartInfo` with RedirectStandardInput/Output/Error, write the
request lines, close stdin, then read both streams. A shell redirect works as well:
`cmd /c exe mcp --exec-port 1212 --console-port 1213 < in.jsonl > out.jsonl 2> err.jsonl`.

## 7. Registering in DSH

DSH loads MCP servers from its profile patch layer:

    %USERPROFILE%\.dsh\profiles\desktop\cordis.patch.yml

That file is a top-level YAML array of loader patch entries. MCP servers are entries whose
`id` starts with `mcp-` and whose `name` is `'@deepseek-ai/dsh-mcp-client'`; the `config`
map carries `serverName`, `transport: stdio`, `command`, `args`, and optional `cwd`,
`env`, `toolCallTimeoutMs`, `failOnStartupError`.

Copy-paste block (also shipped as `docs/mcp-registration.yml`):

    - insert:
        - id: mcp-executor-workbench
          name: '@deepseek-ai/dsh-mcp-client'
          config:
            serverName: executor-workbench
            transport: stdio
            command: '<home>\Documents\<harness>\<workspace>\executor-rebuild\workbench\target\release\executor-workbench.exe'
            args:
              - 'mcp'
              - '--exec-port'
              - '1212'
              - '--console-port'
              - '1213'
            failOnStartupError: false

Append it as a new array element at the end of `cordis.patch.yml`, or merge the inner
list item into the existing `- insert:` block. Do not add it twice: two registrations
would race for 1213 and one would come up with `listener_bound: false`.

After the edit:

1. Restart DSH. MCP servers are Node-side; a page refresh is not enough, and the app must
   be quit and reopened by the user. Never restart DSH from inside an active session.
2. The tools should appear as `mcp__<serverName>__<toolName>`, so
   `mcp__executor-workbench__execute_luau`, `mcp__executor-workbench__console_tail`,
   `mcp__executor-workbench__runtime_status`. Caveat: every MCP server currently
   registered on this machine has a hyphen-free `serverName`, so hyphen sanitisation in
   the tool prefix is untested here. If the tools do not show up under that exact prefix,
   set `serverName: executor_workbench` (underscore) and expect
   `mcp__executor_workbench__*`.
3. Verify with `runtime_status`: expect `exec.port 1212`, `console.port 1213`,
   `console.listener_bound true`. `exec.reachable false` is normal before a module is
   injected.
4. `execute_luau` before injection returns `isError true` with a connect-refused message.
   That is the correct pre-injection behaviour, not a registration bug.

Troubleshooting:

- No tools after restart: check the DSH host log for a spawn error; run the exact
  `command` + `args` from a terminal to confirm the banner appears on stderr.
- `toolCallTimeoutMs` can be left at the default. The three calls are local socket
  operations with short retries (5 attempts, 150 ms apart, for `execute_luau`), and
  `console_tail` never blocks.
- Two consumers on 1213 (MCP plus `executor-workbench console`) do not share frames: the
  module dials one listener. Start the MCP server with `--no-console-listener` if a
  separate console consumer owns 1213.
- The exe path is absolute in the registration; moving or rebuilding to a different
  configuration (debug vs release) requires editing `command`.

This task does not modify `~/.dsh`; registration is a documented, user-applied change.

## 8. Operational notes

- `console_tail` serves a ring buffer of 2048 frames with a server-owned monotonic `seq`
  starting at 0. Use `since_seq` = last seen `seq` + 1 to poll incrementally; `limit` is
  clamped to 1..1000.
- `runtime_status` probes 1212 with a 150 ms connect and then drops it; the module treats
  a dropped connection as a no-op, so probing does not execute anything.
- Console frames are `{seq, level, level_id, message}` with levels 0 print, 1 warn,
  2 error, 3 info; unknown level bytes render as `level_N`. The listener accepts frames up
  to 8 MiB but the module caps its own payload at 400 KiB.
- `execute_luau` is fire-and-forget: a success result means the bytes were accepted by the
  module's socket, not that the script ran. Results and errors come back as console
  frames. Scripts must be non-empty and at most 8 MiB (8388608 bytes); both limits are
  enforced before a socket is opened.
- The server has no sandbox or permission flags of its own. Its safety comes from the
  transport: stdio only, loopback TCP only, no process launch, no filesystem access.
- Known gap: the MCP layer has no tool to select a target process or to read a script
  back; it is a transport for the module that the injector already placed.
