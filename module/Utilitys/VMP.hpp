#pragma once

// ---------------------------------------------------------------------------
// VMProtect integration (OPT-IN - off by default)
// ---------------------------------------------------------------------------
//
// Read this first: VMProtect is not a library you link or call. It is a
// separate, licensed tool that you run over the *finished* Module.dll as a
// post-build step. That tool ships its own SDK header (VMProtectSDK.h), which
// defines VMProtectBegin*() / VMProtectEnd() markers. The tool scans the
// compiled binary for those markers to decide which functions to mutate /
// virtualize.
//
// So the only thing source code can do is say "protect here". That is all
// this header provides.
//
// Behaviour:
//   * LUNAR_VMPROTECT undefined (default) -> every marker expands to ((void)0).
//     No SDK needed, no include needed, and the generated code is unchanged.
//     This is the state the sUNC test builds must stay in.
//   * LUNAR_VMPROTECT defined            -> markers map to the real VMProtect
//     macros, so you also need VMProtectSDK.h on the include path and
//     VMProtect.exe itself to run over the output afterwards.
//
// To enable: add LUNAR_VMPROTECT to Preprocessor Definitions for the config
// you are protecting, add the SDK include dir, build, then run VMProtect on
// Module.dll. Leave it off for normal development builds.
//
// STRENGTH / SIZE: virtualization and ultra meaningfully inflate the binary.
// The project has a 3.5 MB budget, so default to LUNAR_VMP_MUTATION and only
// escalate individual functions to LUNAR_VMP_VIRTUALIZE after checking size.
// ---------------------------------------------------------------------------

#if defined(LUNAR_VMPROTECT)

#include <VMProtectSDK.h>

#define LUNAR_VMP_MUTATION(tag)   VMProtectBeginMutation(tag)
#define LUNAR_VMP_VIRTUALIZE(tag) VMProtectBeginVirtualization(tag)
#define LUNAR_VMP_ULTRA(tag)      VMProtectBeginUltra(tag)
#define LUNAR_VMP_END()           VMProtectEnd()

#else

#define LUNAR_VMP_MUTATION(tag)   ((void)0)
#define LUNAR_VMP_VIRTUALIZE(tag) ((void)0)
#define LUNAR_VMP_ULTRA(tag)      ((void)0)
#define LUNAR_VMP_END()           ((void)0)

#endif

// Placement rules (VMProtect rejects / silently drops a bad region):
//   * Begin and End must be in the same function.
//   * End must sit on a REACHABLE path. A marker after `while (true)` or
//     after an unconditional return is dead code, and MSVC deletes dead code
//     at /O2 before VMProtect ever sees it - the region then never terminates.
//     That is why TcpServer ends its region before its accept loop.
