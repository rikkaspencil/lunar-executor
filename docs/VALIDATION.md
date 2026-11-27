# Offset verification: version-cec3ad5889b447cf to version-2c6fd5e09aaf4cfa

Independent verification of `out/offsets-resolved.json` against `out/dump/host-52320.pe` and the
old build `.text` payload `payload_new.bin` (<archive>, read-only). Every flag and every
count in this document was recomputed by `out/verify/verify_offsets.js`; no value was taken from
the resolution artifact.

## Verdict

**FAIL.** The artifact must not be treated as fully verified.

- 5 of the 9 confirmed functions pass strict independent verification: Print, luaD_throw,
  Luau_Execute, FireMouseHoverEnter, FireMouseHoverLeave.
- 2 of the confirmed functions pass only with a uniqueness caveat: ClassDescriptor_GetProperty and
  FireMouseClick (masked signature prefixes also hit sibling functions, so uniqueness is unproven).
- 2 confirmed functions fail: DisconnectConnect (no xref, first-128 body match 0.50, signature not
  reproduced) and GetCapabilities (prefix matches, tail diverges, signature not reproduced).
- Both cited globals pass: FakeDataModel.Pointer 0x8E16368 and TaskScheduler.Pointer 0x8DA5D98
  hold heap pointers in the dump, the old slots 0x8BCFD50 and 0x8B79128 are zero, and the values
  agree with imtheo-Offsets.hpp.
- All 8 non-confirmed candidates fail independent verification. The worst is FireRightMouseClick,
  which points at FireMouseClick's address 0x3B3CAC0 even though the recorded address 0x3B3CC60
  is a clearly better body match (0.9882 vs 0.7335 over 512 masked bytes).
- 10 symbols are still unresolved, including the four data killers listed at the end of this file.
- 24 re-matches or confirmations are required (list below). The largest risks are the duplicate
  FireRightMouseClick address, the invalid FireTouchInterest, InstanceBridge_Push and CastArgs
  candidates, and the ScriptContextResume candidate that is worse than the recorded address.

## Inputs and integrity

- Dump: `out/dump/host-52320.pe`, 154,566,656 bytes, SHA-256
  `f18b5725f87d706578c0053efc15c51583b5892fc6e4ac495267ecb6592cc0f6`. Recomputed from the file and
  identical to `expected_dump_sha256` and `recorded_dump_sha256`.
- The dump length equals SizeOfImage (0x9368000), so it is a full memory image written to disk and
  file offset equals RVA. Image base 0x7FF658180000. The .text section is [0x1000, 0x643638C),
  which matches the artifact `text_rva` / `text_end` exactly.
- Old payload: `payload_new.bin`, 105,667,404 bytes, SHA-256 `05dfbcb1c7ff337b937b4b9ab532b9844745be55ae6bc0c1fb6fea2c835e731d`.
  It is used as the old build .text with base RVA 0x1000 (old range [0x1000, 0x64C6B4C)); every old
  function RVA in the artifact is inside that range. Old prologues are plausible except
  CreateDataModel, whose old RVA 0x426BC70 points 2 bytes into an instruction in the old payload.
  That is consistent with the artifact note "old declared RVA points 2 bytes into an instruction".
- Artifact internal consistency: claimed `recorded_confirmed_count` 11 equals the recomputed
  9 confirmed functions plus 2 cited data symbols. 19 symbols carry a new RVA (11 confirmed plus
  8 candidates). No confirmed symbol disagrees with its recorded RVA, and no expected RVA
  disagrees with its recorded RVA.

## Method (independent recomputation)

- Masked matching implemented from scratch: wildcards are placed on rel32 operands of E8/E9 and
  0F 80-8F, on RIP-relative disp32 (modrm mod=00 rm=101), and on movabs imm64. Body ratios are
  reported for the first 128, first 256 and first 512 bytes.
- Signature search: a masked signature of the old function prefix (artifact `anchor_bytes` length)
  is searched over the entire new .text with up to five exact 8-byte anchors and a tolerance of
  8 percent of unmasked bytes. Hits are reported with and without tolerance.
- Xrefs: single pass over .text collecting E8/E9/0F8x rel32 targets, plus an absolute 8-byte
  virtual-address scan over the whole image for indirect references.
- Function boundaries: prologue family check, preceding 0xCC run, first 8-byte padding run after
  the function start as body end, then duplicate and mid-function checks against all other
  resolved addresses. Note that the 512-byte window can extend past a short function into its
  neighbours; the first-128 window is the primary equivalence metric, which is why luaD_throw
  passes with a first-128 ratio of 1.0 even though its 512-byte ratio is 0.466.
- Globals: dumped slot values read at the cited RVAs, checked for nonzero, heap-like value
  (outside image, 16-byte aligned) and old-slot zero.
- imtheo-Offsets.hpp parsed as namespaces and compared with module/RBX/update.hpp.
- No archive file was executed, no Roblox, no GUI, no network, no git writes, no changes to
  module/ or tools/offsetctl/.

## Confirmed symbols

| Symbol | Kind | Old RVA | New RVA | Artifact status / conf | Verdict | Indep conf | Prologue | Sig hits / tolerance | Direct xrefs / abs | Body 128 / 512 masked |
|---|---|---|---|---|---|---|---|---|---|---|
| Print | fn | 0x1c65a30 | 0x1bf4f90 | confirmed 0.98 | PASS | 0.95 | known | 1/17 | 1097 / 0 | 1 / 1 |
| luaD_throw | fn | 0x259b470 | 0x2551bb0 | confirmed 0.8 | PASS | 0.9 | known | 1/14 | 591 / 0 | 1 / 0.466 |
| Luau_Execute | fn | 0x25cb0d0 | 0x258e0c0 | confirmed 0.97 | PASS | 0.95 | known | 1/14 | 4 / 0 | 0.9565 / 0.9381 |
| ClassDescriptor_GetProperty | fn | 0x1ca05a0 | 0x1c2f7d0 | confirmed 0.98 | WARN | 0.85 | known | 4/16 | 31 / 0 | 1 / 0.9871 |
| GetCapabilities | fn | 0x1ca23e0 | 0x1c31460 | confirmed 0.85 | FAIL | 0.7 | known | 0/9 | 23 / 0 | 0.9 / 0.2159 |
| FireMouseClick | fn | 0x3bc8c60 | 0x3b3cac0 | confirmed 0.97 | WARN | 0.7 | known | 2/15 | 3 / 0 | 0.9911 / 0.9953 |
| FireMouseHoverEnter | fn | 0x3bca250 | 0x3b3e030 | confirmed 0.97 | PASS | 0.95 | known | 1/15 | 1 / 0 | 1 / 0.9906 |
| FireMouseHoverLeave | fn | 0x3bca3f0 | 0x3b3e1d0 | confirmed 0.97 | PASS | 0.95 | known | 1/16 | 1 / 0 | 0.9655 / 0.9762 |
| DisconnectConnect | fn | 0x41547c0 | 0x40f6670 | confirmed 0.72 | FAIL | 0.45 | known | 0/15 | 0 / 0 | 0.5 / 0.4783 |
| Scheduler_TaskScheduler | data | 0x8b79128 | 0x8da5d98 | resolved_cited 0.9 | PASS | 0.9 | - | - | - / - | slot ptr |
| FakeDataModelPointer | data | 0x8bcfd50 | 0x8e16368 | resolved_cited 0.9 | PASS | 0.9 | - | - | - / - | slot ptr |

## Candidates (artifact status is not confirmed)

| Symbol | Kind | Old RVA | New RVA | Artifact status / conf | Verdict | Indep conf | Prologue | Sig hits / tolerance | Direct xrefs / abs | Body 128 / 512 masked |
|---|---|---|---|---|---|---|---|---|---|---|
| ScriptContextResume | fn | 0x423c6f0 | 0x49e7330 | candidate_differs_from_recorded 0.8 | CANDIDATE_FAIL | 0.45 | known | 0/16 | 2 / 0 | 0.4071 / 0.1341 |
| TaskDefer | fn | 0x4305390 | 0x310e230 | candidate_differs_from_recorded 0.55 | CANDIDATE_FAIL | 0.45 | known | 0/16 | 1 / 0 | 0.4667 / 0.1379 |
| CastArgs | fn | 0x40ed3f0 | 0x408a12b | unresolved_mismatch 0 | CANDIDATE_FAIL | 0.1 | int3_padding | 0/16 | 0 / 0 | 0.4052 / 0.3614 |
| FireTouchInterest | fn | 0x14dac20 | 0x13ede10 | unresolved_mismatch 0 | CANDIDATE_FAIL | 0.35 | known | 0/19 | 4 / 0 | 0.0667 / 0.2813 |
| InstanceBridge_Push | fn | 0x417a040 | 0x3e410f0 | unresolved_mismatch 0 | CANDIDATE_FAIL | 0.25 | unclassified_plausible | 0/15 | 0 / 0 | 0.1308 / 0.1273 |
| ClassDescriptor_GetPropertyData | fn | 0x29b8010 | 0x1c51a10 | unresolved_anchors 0 | CANDIDATE_FAIL | 0.25 | unclassified_plausible | 0/14 | 0 / 0 | 0.049 / 0.1273 |
| FireProximityPrompt | fn | 0x30e9d90 | 0x33a5880 | unresolved_mismatch 0 | CANDIDATE_FAIL | 0.45 | unclassified_plausible | 0/15 | 0 / 0 | 0.4423 / 0.1574 |
| FireRightMouseClick | fn | 0x3bc8e00 | 0x3b3cac0 | candidate_differs_from_recorded 0.97 | FAIL | 0.1 | known | 2/15 | 3 / 0 | 0.9911 / 0.7335 |

## Unresolved

| Symbol | Kind | Old RVA | New RVA | Artifact status / conf | Verdict | Indep conf | Prologue | Sig hits / tolerance | Direct xrefs / abs | Body 128 / 512 masked |
|---|---|---|---|---|---|---|---|---|---|---|
| OpcodeLookupTable | data | 0x6f7fc40 | - | unresolved_no_signature 0 | UNRESOLVED | 0 | - | - | - / - | - |
| GetLuaStateForInstance | fn | 0x41921c0 | - | unresolved_no_hit 0.85 | UNRESOLVED | 0 | - | - | - / - | - |
| LuaVMLoad | fn | 0x4188af0 | - | unresolved_no_hit 0 | UNRESOLVED | 0 | - | - | - / - | - |
| CreateDataModel | fn | 0x426bc70 | - | unresolved_no_hit 0 | UNRESOLVED | 0 | - | - | - / - | - |
| RobloxThread_GetTlsPointer | data | 0x6bb0 | - | unresolved_no_signature 0 | UNRESOLVED | 0 | - | - | - / - | - |
| LuaO_NilObject | data | 0x6504708 | - | unresolved_no_signature 0 | UNRESOLVED | 0 | - | - | - / - | - |
| LuaH_DummyNode | data | 0x6500e48 | - | unresolved_no_signature 0 | UNRESOLVED | 0 | - | - | - / - | - |
| k_table | data | 0x827b210 | - | unresolved_no_signature 0 | UNRESOLVED | 0 | - | - | - / - | - |
| TaskSchedulerTargetFps | data | 0x83e7808 | - | unresolved_no_signature 0 | UNRESOLVED | 0 | - | - | - / - | - |
| RobloxThread_IdentityPtr | data | 0x835ad38 | - | unresolved_no_signature 0 | UNRESOLVED | 0 | - | - | - / - | - |

## Duplicates, overlap and boundary findings

- FireMouseClick and FireRightMouseClick share 0x3B3CAC0. Masked body ratio over 512 bytes:
  FireMouseClick 0.9953, FireRightMouseClick at the same address 0.7335, FireRightMouseClick at
  the recorded 0x3B3CC60 0.9882. The address belongs to FireMouseClick. FireRightMouseClick must
  move to 0x3B3CC60 and be confirmed.
- No resolved symbol falls inside the body of another resolved function (body extents were
  computed from the first 8-byte 0xCC padding run after each start).
- CastArgs candidate 0x408A12B begins six 0xCC bytes before an unaligned prologue at 0x408A131.
  It is not a function start and the status is unresolved.
- InstanceBridge_Push candidate 0x3E410F0 begins mid-instruction (24 48 39 77 ...), not a prologue.
- FireTouchInterest candidate 0x13EDE10 has a valid-looking prologue family but a first-128 masked
  body ratio of 0.0667 and no signature reproduction; it is a different function.
- ScriptContextResume candidate 0x49E7330 body ratios 0.4071 (128) and 0.1341 (512) are worse than
  the recorded 0x41D21D0 (0.8496 and 0.3864, 38 direct call xrefs). The recorded address should be
  preferred.
- TaskDefer candidate 0x310E230 (0.4667 and 0.1379) and recorded 0x1613250 (0.3917 and 0.1335) are
  both weak; neither can be accepted without runtime confirmation.
- GetLuaStateForInstance has no accepted new RVA, but the recorded candidate 0x412F350 is
  plausible: 13 bytes of 0xCC before the start, known prologue family, first-128 ratio 0.5714,
  first-256 ratio 0.7593, and one direct call xref. Confirm or re-match it.

## Globals (imtheo cited)

| Global | Slot RVA | Dump value | Check | Verdict |
|---|---|---|---|---|
| FakeDataModel.Pointer | 0x8e16368 | 0x1abfba1e4d0 | heap pointer, outside image, 16-byte aligned | PASS |
| TaskScheduler.Pointer | 0x8da5d98 | 0x1abfb987400 | heap pointer, outside image, 16-byte aligned | PASS |
| VisualEngine.Pointer (imtheo extra) | 0x8896b98 | 0x1ab846840d0 | heap pointer, outside image, 16-byte aligned | PASS |
| old FakeDataModelPointer slot 0x8bcfd50 | 0x8bcfd50 | 0x0 | zero (expected) | PASS |
| old TaskScheduler slot 0x8b79128 | 0x8b79128 | 0x0 | zero (expected) | PASS |

Additional cross-checks: imtheo FakeDataModel.Pointer 0x8E16368 and TaskScheduler.Pointer
0x8DA5D98 equal the resolved artifact values; imtheo VisualEngine.Pointer 0x8896B98 is not part of
the resolved artifact but holds a plausible heap pointer 0x1AB846840D0.

## Struct offsets (report only)

| Field | imtheo | update.hpp | Verdict | Note |
|---|---|---|---|---|
| DataModel.GameLoaded | 0x5b8 | 0x5b8 | PASS | module constant must be re-matched to the imtheo value for version-2c6fd5e09aaf4cfa |
| DataModel.ScriptContext | 0x440 | 0x440 | PASS | same value in both sources |
| FakeDataModel.RealDataModel | 0x1f8 | 0x1f8 | PASS | fake to real DataModel |
| TaskScheduler.JobStart | 0xc8 | 0xc8 | PASS | job list begin |
| TaskScheduler.JobEnd | 0xd0 | 0xd0 | PASS | job list end |
| TaskScheduler.JobName | 0x18 | 0xf8 | INFO | imtheo field is JobName (0x18); update.hpp calls it JobTypeName (0xf8): different fields, not a direct contradiction, runtime confirmation needed |
| RenderJob.RenderView | 0x1e0 | 0x1e0 | PASS | render job to render view |
| RenderJob.RealDataModel | 0x1f0 | 0x1f8 | INFO | RenderJob.RealDataModel is 0x1f0 while update.hpp FakeDataModelToDataModel is 0x1f8: different object path, not a direct contradiction but worth runtime confirmation |
| ScriptContext.RequireBypass | 0x0 | 0x975 | INFO | offset 0x0 in imtheo; update.hpp ExtraSpace.RequireBypass is 0x975, different field meaning, runtime confirmation needed |
| DataModel.GameLoaded heap check | 0x5b8 | 0x5b8 | NOT_VERIFIABLE | image-only dump: the DataModel heap object is not present in host-52320.pe, so no byte in the file proves the GameLoaded offset |

The dump contains image pages only, so heap object layouts cannot be byte-verified. GameLoaded
0x5B8 is consistent between imtheo and the current module header (module/RBX/update.hpp already
carries 0x5B8 at verification time), but it is a struct offset in a heap object and is therefore
NOT verifiable from this dump. It must be confirmed at runtime against a live DataModel.

## Confidence inflation

| Symbol | Artifact conf | Independent conf | Delta | Reason |
|---|---|---|---|---|
| ScriptContextResume | 0.8 | 0.45 | 0.35 | weak or non-unique independent evidence |
| DisconnectConnect | 0.72 | 0.45 | 0.27 | weak or non-unique independent evidence |
| FireMouseClick | 0.97 | 0.7 | 0.27 | weak or non-unique independent evidence |
| FireRightMouseClick | 0.97 | 0.1 | 0.87 | weak or non-unique independent evidence |

Notes:
- FireRightMouseClick is the clearest case: 0.97 claimed, 0.10 independent, because the address is
  a duplicate and the body match of the recorded address is far better.
- FireMouseClick keeps 0.70 independent confidence because the address body matches almost
  perfectly, but its masked signature also hits the sibling function, so uniqueness is not proven.
- ClassDescriptor_GetProperty (0.98 claimed) and FireMouseClick are listed in
  `summary.uniqueness_gaps`: the candidate is reproduced but the masked prefix hits 4 and 2
  functions respectively.
- luaD_throw is under-claimed rather than inflated: artifact 0.80, independent 0.90.

## Required re-matches

| # | Symbol | Reason | Action |
|---|---|---|---|
| 1 | OpcodeLookupTable | data symbol has no build-independent content signature in the artifact | external reference or runtime slot read |
| 2 | ScriptContextResume | masked signature not reproduced; first-128 masked ratio 0.4071 < 0.5 | re-resolve with runtime confirmation |
| 3 | ScriptContextResume | recorded address has better body match than resolved candidate | switch to recorded RVA and confirm |
| 4 | GetLuaStateForInstance | unresolved in the artifact; no new RVA; recorded candidate 0x412f350 assessed: prologue known, first128 masked ratio 0.5714, xref 1 | confirm recorded candidate or re-match |
| 5 | LuaVMLoad | unresolved in the artifact; no new RVA | re-match |
| 6 | TaskDefer | masked signature not reproduced; first-128 masked ratio 0.4667 < 0.5 | re-resolve with runtime confirmation |
| 7 | CreateDataModel | unresolved in the artifact; no new RVA | re-match |
| 8 | CastArgs | bad prologue: int3_padding; masked signature not reproduced; first-128 masked ratio 0.4052 < 0.5 | re-resolve with runtime confirmation |
| 9 | FireTouchInterest | masked signature not reproduced; first-128 masked ratio 0.0667 < 0.5 | re-resolve with runtime confirmation |
| 10 | DisconnectConnect | masked signature not reproduced | re-resolve with runtime confirmation |
| 11 | InstanceBridge_Push | masked signature not reproduced; first-128 masked ratio 0.1308 < 0.5 | re-resolve with runtime confirmation |
| 12 | ClassDescriptor_GetPropertyData | masked signature not reproduced; first-128 masked ratio 0.049 < 0.5 | re-resolve with runtime confirmation |
| 13 | ClassDescriptor_GetProperty | masked signature not unique (4 hits); uniqueness unproven | add disambiguating anchor |
| 14 | GetCapabilities | masked signature not reproduced | re-resolve with runtime confirmation |
| 15 | FireMouseClick | masked signature not unique (2 hits); uniqueness unproven | add disambiguating anchor |
| 16 | FireRightMouseClick | mis-resolved: duplicate address owned by FireMouseClick | re-resolve with runtime confirmation |
| 17 | FireRightMouseClick | recorded address has better body match than resolved candidate | switch to recorded RVA and confirm |
| 18 | FireProximityPrompt | masked signature not reproduced; first-128 masked ratio 0.4423 < 0.5 | re-resolve with runtime confirmation |
| 19 | RobloxThread_GetTlsPointer | data symbol has no build-independent content signature in the artifact | external reference or runtime slot read |
| 20 | LuaO_NilObject | data symbol has no build-independent content signature in the artifact | external reference or runtime slot read |
| 21 | LuaH_DummyNode | data symbol has no build-independent content signature in the artifact | external reference or runtime slot read |
| 22 | k_table | data symbol has no build-independent content signature in the artifact | external reference or runtime slot read |
| 23 | TaskSchedulerTargetFps | data symbol has no build-independent content signature in the artifact | external reference or runtime slot read |
| 24 | RobloxThread_IdentityPtr | data symbol has no build-independent content signature in the artifact | external reference or runtime slot read |

## Limitations

- Image-only dump: heap pages and live objects are absent, so every struct offset (DataModel,
  Instance, connection, Scheduler, Render and related) is source-comparison only and cannot be
  byte-verified. Only the two image-resident singleton pointer slots are verifiable.
- The old payload has no PE header in this scope; its use as cec3ad .text at RVA 0x1000 is the
  premise given by the task, not an independently derived mapping.
- The mask model is coarse by design (no complete x86-64 instruction decoder): rel32, RIP-relative
  disp32 and movabs imm64 are masked, other immediates and stack displacements are compared
  literally. Body ratios are therefore lower bounds for semantic equivalence, and a single changed
  immediate can break a masked signature even for a correct function.
- Direct xref scanning only sees E8/E9/0F8x; indirect calls registered at runtime (heap vtables)
  are invisible in the image.
- Body windows are fixed 128/256/512 byte windows starting at the function start. For functions
  shorter than 512 bytes the window includes following functions, so the 512 ratio can be low for
  a correct short function; the first-128 ratio is the primary check.
- Independent confidence is a deterministic heuristic over the checks above, not a probability.

## Reproduction

```
node out/verify/verify_offsets.js
```

Reads the dump, the old payload, the resolution artifact and imtheo header; writes
`out/offsets-verify.json`. No execution of archive files, no Roblox, no network.
