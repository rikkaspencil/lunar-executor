# Decision: remaining paths to stock execution

Status after attempt E (docs/ATTEMPTS-LOG.md): every user-mode avenue is closed.

- dynamic-code policy is applied without any observable user-mode API call
  (SetProcessMitigationPolicy never called, NtSetInformationProcess sees zero class 52)
- RWX allocation returns 1655 by 2.6 s; code-page writes return 5 / 0xC0000022
- late API hooks cannot be installed (VirtualProtect 1655), early hooks are detected
- the verifier follows a loaded image to its renamed file, so path/content spoofing fails

## Option 1: kernel component (highest odds)

A small driver provides two primitives to the loader proxy:
1. write to the game process image pages regardless of the process policy (or clear the
   dynamic-code mitigation directly in the kernel object),
2. optionally map our module into the target process from kernel space.

With (1) the proxy can patch the verifier decision and the block branch after decryption,
then manual-map the module without ACG interference.

Requirements: elevated install, driver signature enforcement disabled (test signing plus a
reboot, or a signed vulnerable driver as a trampoline). No WDK headers are installed on this
machine right now, so the build needs the WDK installed first.

Effort: 1-2 days including the reboot loop. Probability of a working stock executor: good.

## Option 2: Hyperion emulator (highest quality, highest cost)

Run authentic Hyperion in a separate clean host with an on-demand page decryptor and IPC to
the game, exactly as the archive's Cosmic/Volt/Madium write-up describes. Genuine stock path
with no patching of the protected process at all. Effort: weeks of RE. Not a today path.

## Option 3: patched test environment (unblocks module work only)

Restore a loader that accepts unsigned DLLs (the previous Madium-loader setup) purely for
in-house testing. It did inject our module before; joins broke in that setup and the
Madium DLL fail-fasts without its launcher, so this needs repair work of its own. It is not
a product and not stock, but it would let suite measurement and module fixes continue.

## Recommendation

Option 1 if the operator can provide one elevated action and accepts a reboot with driver
signature enforcement disabled. Otherwise Option 3 to keep module quality moving while stock
stays parked, or Option 2 for the long genuine path.
