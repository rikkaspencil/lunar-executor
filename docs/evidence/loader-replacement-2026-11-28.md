# Loader replacement path (round 134)

Approach: replace RobloxPlayerBeta.dll (the loader, exports one function "run") with our own
forwarder DLL that points "run" at the original file renamed to RobloxPlayerBeta_orig.dll,
loads the original in DllMain, and manual-maps Lunar-Module.dll after the engine starts.
The proxy source lives in tools/proxyloader (proxy.cpp, our code).

Results:
1. Proxy with plain forwarding: the game starts (player log reaches asset loading and
   RbxTransport), then dies at ~4.3 s with:
   [DFLog::ClientBlockedImage] Blocked DLL: ...\version-2c6fd5e09aaf4cfa\robloxplayerbeta.dll
   So Hyperion detects the unsigned replacement loader itself and terminates.
2. Patching ntdll!LdrRegisterDllNotification to a success stub inside the proxy before
   loading the original: same block line, same death. Hyperion's blocked-image decision is
   not made through that export.
3. Unlinking the proxy module from the PEB loader lists in DllMain: client dies even
   earlier, no blocked line; the game apparently needs the loader module reachable or the
   unlink breaks startup.

Conclusion: replacing the loader gets us code execution before Hyperion, but Hyperion
verifies the loader image itself and kills the process. A working loader must either be
signed like the original or patch the blocked-image logic in memory before it runs. The
proxy can do the latter (it is in-process from the first instruction), which is the next
step: locate the "Blocked DLL" reporting and termination path in the loaded original and
neutralise it, then start the manual map.

# Loader replacement, iteration 2 (round 135)

The proxy loader (tools/proxyloader) gets the game running: the player log reaches asset
loading and RbxTransport, then at ~3.9 s Hyperion logs

  [DFLog::ClientBlockedImage] Blocked DLL: ...\version-2c6fd5e09aaf4cfa\robloxplayerbeta.dll

and the process exits. Counters attempted from inside the proxy, all ineffective:

1. ntdll!LdrRegisterDllNotification patched to a success stub before loading the original:
   block line still appears.
2. Proxy removed from the PEB loader lists: client dies even earlier.
3. Loader entry FullDllName retargeted to a signed copy of the original file: the log still
   reports the version-directory path, so the check does not read that field.
4. Proxy DLL signed with a locally trusted code-signing certificate (WinVerifyTrust says
   Valid): still blocked, so the check is pinned to Roblox signatures or file hashes.
5. ntdll!NtTerminateProcess patched to log a callstack and return 0: no log written and the
   process still exits, so termination does not go through that export (likely fail-fast or
   a direct syscall).

Next: patch RtlExitUserProcess / ExitProcess paths and capture the stack there, or hook the
blocked-image logger by locating its caller at runtime (the format string has no static code
references in the image, so the logging goes through an indirect category table).

# Dynamic code policy and encrypted game image (round 136)

Decisive finding: the client enables the Windows process dynamic code policy (ACG).
VirtualProtect to PAGE_EXECUTE_READWRITE on game code fails with error 1655
("The operation was blocked as the process prohibits dynamic code generation"), and
VirtualProtect to PAGE_READWRITE on the same page fails with error 5 after init. This
explains every earlier failure: remote RWX allocation, shellcode threads, manual maps and
runtime patches are all blocked by policy, not by a hook.

The IDA flat dump host-52320-flat.pe is a dump of the running RobloxPlayerBeta.exe
(143 MB image, 154 MB file), not the loader DLL. The blocked-image reporting lives in the
main game image: the verifier routine at RVA 0x4E51790 calls a check and takes the
"ClientBlockedImage" path when the result is non-zero; at RVA 0x4E52B74 the code is
"test al, al ; jz continue", so forcing al to zero skips only the block path.

From the loader proxy (which runs before the policy is applied) the full routine at
0x4E51790 was patched to "xor eax,eax; ret": the write succeeded but the client died before
the original loader finished loading, because the game image is still encrypted at that
point (on-disk bytes at 0x4E51790 are ciphertext; they decrypt later at runtime). The
surgical two-byte patch at 0x4E52B74 applies but the process dies the same way, for the same
reason: patching pre-decryption memory corrupts the decryption result.

Next: have the proxy poll the target page and patch only after it holds the decrypted
instructions (readable bytes matching the IDA disassembly), which is after decryption but
before/around the policy being set. Log timings to find the window.

# Proxy loader: ordering constraints (round 137)

Working proxy configuration: load the original loader from DllMain first, then let the game
run; it reaches ~4 s and is killed by ClientBlockedImage. Adding threads before the
LoadLibrary call (patch poller, mapping worker) makes the process die immediately: thread
creation during the loader lock (we are inside DllMain) blocks the new threads and the game
never starts.

Mapping the module synchronously inside DllMain crashes inside MapImage (no trace after
"mapping module"), so the image must be prepared outside DllMain, but after ACG is applied
VirtualAlloc PAGE_EXECUTE_READWRITE fails (error 1655). That is the ordering problem to
solve: allocate executable memory before ACG without doing CRT/thread work under the loader
lock.

Known-good facts for the next iteration:
- original loader load in DllMain works, game starts, block at ~4 s
- ACG blocks RWX after init (1655) and image-page writes after init (5)
- block branch is "84 C0 74 .." at main module RVA 0x4E52B74 once decrypted
- encrypted image bytes until Hyperion decrypts, so patching before decryption corrupts it

Options: allocate the image and copy/relocate with raw Win32 calls (no std::vector, no
threads) before loading the original, then start threads after LoadLibrary returns; or hook
the decrypt routine from the proxy and patch immediately after it runs.
