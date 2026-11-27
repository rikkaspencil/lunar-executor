# scripts/live

W8 live test rig for executor-rebuild. Every script is loopback-only, launches
no GUI and never starts Roblox; the operator starts the client, these scripts
check it and inject the built module.

On this host the PowerShell execution policy is restricted, so invoke the
scripts through a bypass process:

`
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\live\preflight.ps1
`

## Order

`
# 1. preflight: client pid/path, injector, module DLL, workbench status
pwsh -NoProfile -File scripts\live\preflight.ps1
pwsh -NoProfile -File scripts\live\preflight.ps1 -Json

# 2. inject with retries (waits for 127.0.0.1:1212 afterwards)
pwsh -NoProfile -File scripts\live\inject.ps1
pwsh -NoProfile -File scripts\live\inject.ps1 -Retries 5 -ClientName RobloxPlayerBeta.exe

# 3. smoke: print, GetService, hookfunction, Drawing, file, localhost HttpGet
pwsh -NoProfile -File scripts\live\smoke.ps1

# 4. sUNC 2.1.5 suite, parsed into out/live/sunc-report.json
pwsh -NoProfile -File scripts\live\sunc.ps1

# or the whole chain
pwsh -NoProfile -File scripts\live\run-all.ps1

# offline self check with the mock module (never touches a client)
pwsh -NoProfile -File scripts\live\run-all.ps1 -Mode Mock -SkipInject -SkipSunc -ExecPort 50121 -ConsolePort 50122
`

Exit codes:

`
preflight  0 pass, 1 gating check failed, 2 setup error
inject     0 injected, 1 gave up, 2 setup error
smoke      0 all probes ok, 1 probe failed/timed out, 2 setup error
sunc       0 suite passed, 1 failed or no summary, 124 timeout, 2 setup error
run-all    0 every executed stage passed, 1 otherwise
`

inject refuses to run when 127.0.0.1:1212 already accepts connections (module
already loaded); pass -Force to override. run-all stops after a failed
preflight, and a failed injection blocks smoke and sUNC so no script is sent to
an unverified target.

Reports: `out/live/preflight-report.json`,
`out/live/inject-report.json`,
`out/live/smoke-report.json`,
`out/live/sunc-report.json`,
`out/live/live-report.json`. Timestamped logs sit next to them.

## Ports

- 1212: script channel, the module listens; preflight/inject probe it, smoke and
  sunc send frames to it.
- 1213: console channel, the script binds it and the module dials in.
- an ephemeral 127.0.0.1 port for the HttpGet probe's one-shot HTTP server.

Only one console consumer at a time: do not run the workbench console CLI or MCP
while smoke/sunc is listening on 1213. Pass another port with -ConsolePort only
if the module is configured for it.

## Mock validation

`pwsh -NoProfile -File tests\live\run-live-tests.ps1` drives all four
scripts against tests/live/mock-module.ps1 on ephemeral ports. That is the
offline gate; it also re-runs the workbench cargo tests.
