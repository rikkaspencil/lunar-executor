# Implementation plan and milestones

| M | Content | Gate |
|---|---|---|
| M0 | scaffold, vendoring, audit, retarget, first build | Lunar-Module.dll links Release x64 |
| M1 | injector, workbench protocol, probe DLL | probe DLL logs from inside the patched client |
| M2 | offsetctl + offset port + module entry | module attaches, hooks install, print round-trip |
| M3 | sUNC triage, Drawing, input, files, HTTP, RakNet | sUNC >= 90%, 15 min stable |
| M4 | live automation, docs, restore checks, tag | acceptance report green, v0.1.0 |

Critical path: offsets. The module targets version-cec3ad5889b447cf (Oct 10, 2026); the
installed client is version-2c6fd5e09aaf4cfa (Nov 23, 2026). Hardcoded RVAs in
module/RBX/update.hpp must be refreshed before the first live attach. If M2 has no live
attach within 8 working days of starting the port, reassess scope instead of sinking time.

Workstreams: W1 infra, W2 module port, W3 offsets, W4 workbench, W5 QA/live rig. Disjoint
write scopes; Lead integrates and runs live acceptance.
