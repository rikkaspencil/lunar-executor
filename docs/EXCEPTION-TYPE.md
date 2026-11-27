# Exception type identification: lua_exception (RVA 0x80CDCB0)

Offline RTTI read of the runtime image dump for the failed closure execution. No live client was
touched. Date: 2026-11-27.

## TL;DR

- The live throw was `throw lua_exception(L, status)`, demangled from `.?AVlua_exception@@`.
- Exact class: `lua_exception`, global namespace, no namespace segment, direct base `std::exception`.
- The pointer in `ExceptionInformation[2]` (0x7FF7AFCFDCB0, RVA 0x80CDCB0) is the MSVC `ThrowInfo`,
  not a `type_info`. The `type_info` is reached through the ThrowInfo chain and lives at RVA 0x81BFAF8.
- Meaning: `lua_exception` is the C++ wrapper for a Luau runtime error that crossed the VM boundary
  into engine C++ code. It is a script error wrapper, not a Byfron capability or sandbox failure.
- Payload: a `lua_State*` at +0x18 and an int Lua status at +0x20. `what()` returns the actual
  Lua error string for status 2, and a canned per-status string otherwise.

## Dump identity and address mapping

File: <home>\AppData\Local\Temp\executor-dump\host-52320.pe

| Field | Value |
| --- | --- |
| File size | 0x9368000 (154,566,656 bytes) |
| PE ImageBase | 0x7FF658180000 |
| SizeOfImage | 0x9368000 |
| Mapping | RVA == file offset (flat image) |
| VERSIONINFO InternalName | RobloxApp.exe |
| VERSIONINFO ProductName | Roblox |
| VERSIONINFO FileVersion | 0, 748, 0, 7481526 (0.748.0) |

Verification that the body is flat: file size equals SizeOfImage exactly, and 0x1000 (the .text VA)
holds real x64 code (`49 89 c0 48 8b 4c 24 20 ...`) while the header's stale pointer 0x600 is NULLs.

Caveat for anyone reusing the dump headers: the section table in the raw dump has bogus
`PointerToRawData` values (for example .text VA 0x1000 but raw pointer 0x600) and the section names
are overwritten. The IDA copy <home>\AppData\Local\Temp\madium-ida\host-52320-flat.pe has
those header fields repaired to raw == VA, and its body is byte identical to the raw dump (166
differing bytes, all inside the PE header area 0x1A5..0x477). Both resolve RVA 0x80CDCB0 to the same
bytes. Use the flat copy for IDA work, and trust `RVA == file offset`, not the raw header pointers.

The live exception record:

    ExceptionCode           = 0xE06D7363 (MSVC C++ exception)
    ExceptionInformation[0] = 0x19930520 (EH magic)
    ExceptionInformation[1] = live pointer to the thrown object copy
    ExceptionInformation[2] = 0x7FF7AFCFDCB0 -> RVA 0x80CDCB0 (ThrowInfo)
    ExceptionInformation[3] = 0x7FF7A7C30000 (runtime image base for RVA fixups)

## Why this is a ThrowInfo, not a type_info

`_CxxThrowException(void* pObject, ThrowInfo* pTI)` puts the ThrowInfo in slot 2. A type_info pointer
never appears in the exception record itself. The ThrowInfo is a 16-byte record of RVAs:

    struct ThrowInfo {          // x64, all members 32-bit RVAs
        uint32 attributes;          // +0x00
        uint32 pmfnUnwind;          // +0x04  destructor used during unwind
        uint32 pForwardCompat;      // +0x08
        uint32 pCatchableTypeArray; // +0x0C
    };

The target record decodes cleanly as a ThrowInfo, which is the first confirmation:

    RVA 0x80CDCB0:
    0x080cdcb0  00 00 00 00 50 a7 6c 00 00 00 00 00 98 dc 0c 08  |....P.l.........|

    attributes          = 0x00000000  (no const, volatile or unaligned flags)
    pmfnUnwind          = 0x006CA750  (RVA of the destructor, see below)
    pForwardCompat      = 0x00000000
    pCatchableTypeArray = 0x080CDC98

## The chain to the type name

    ThrowInfo 0x80CDCB0
      +0x0C -> CatchableTypeArray 0x80CDC98
                 n = 2
                 [0] -> CatchableType 0x80CDC70 -> TypeDescriptor 0x81BFAF8  ".?AVlua_exception@@"
                 [1] -> CatchableType 0x80CBB98 -> TypeDescriptor 0x81BBB98  ".?AVexception@std@@"

CatchableTypeArray at RVA 0x80CDC98:

    0x080cdc98  02 00 00 00 70 dc 0c 08 98 bb 0c 08 00 00 00 00  |....p...........|

    count = 2
    [0]   = 0x080CDC70
    [1]   = 0x080CBB98

CatchableType records (16 bytes each):

    0x080cdc70  00 00 00 00 f8 fa 1b 08 00 00 00 00 ff ff ff ff  |................|
    0x080cbb98  00 00 00 00 98 bb 1b 08 00 00 00 00 ff ff ff ff  |................|

    +0x00 properties = 0  (simple type, no virtual bases, not by-reference-only)
    +0x04 pType      = 0x081BFAF8 / 0x081BBB98   (RVA of TypeDescriptor)
    +0x08 pCopyCtor  = 0
    +0x0C pUnwind    = 0xFFFFFFFF (sentinel)

Order matters: entry 0 is the exact thrown type, entry 1 is its base. So the dynamic type of the
thrown object is `lua_exception`, and it is also catchable as `std::exception`.

## TypeDescriptor for lua_exception (RVA 0x81BFAF8)

MSVC x64 TypeDescriptor layout is a 16-byte header followed by the mangled name inline:

    struct TypeDescriptor {
        void* pVFTable;   // +0x00  points at ??_7type_info@@6B@
        void* spare;      // +0x08  always 0 here
        char  name[];     // +0x10  mangled name, NUL terminated
    };

Bytes:

    0x081bfaf8  b8 ab 6a 5e f6 7f 00 00 00 00 00 00 00 00 00 00  |..j^............|
    0x081bfb08  2e 3f 41 56 6c 75 61 5f 65 78 63 65 70 74 69 6f  |.?AVlua_exceptio|
    0x081bfb18  6e 40 40 00 00 00 00 00 b8 ab 6a 5e f6 7f 00 00  |n@@.......j^....|

    pVFTable = 0x7FF65E6AABB8  -> RVA 0x652ABB8  (type_info vtable)
    spare    = 0
    name     = ".?AVlua_exception@@"  (18 characters plus NUL)
    next descriptor starts at 0x81BFB20

Base class descriptor (entry 1), RVA 0x81BBB98:

    0x081bbb98  b8 ab 6a 5e f6 7f 00 00 00 00 00 00 00 00 00 00  |..j^............|
    0x081bbba8  2e 3f 41 56 65 78 63 65 70 74 69 6f 6e 40 73 74  |.?AVexception@st|
    0x081bbbb8  64 40 40 00 00 00 00 00 b8 ab 6a 5e f6 7f 00 00  |d@@.......j^....|

    name = ".?AVexception@std@@"  ->  class std::exception

The shared vtable pointer 0x7FF65E6AABB8 (RVA 0x652ABB8) is `??_7type_info@@6B@`. Its own -8 slot points
at CompleteObjectLocator RVA 0x75BC388, whose pTypeDescriptor resolves to the mangled name
`.?AVtype_info@@`. That confirms all three records are genuine MSVC RTTI, not lookalike data.

## Demangled names

| RVA | Mangled | Demangled | Role |
| --- | --- | --- | --- |
| 0x81BFAF8 | `.?AVlua_exception@@` | `class lua_exception` | exact thrown type, global namespace |
| 0x81BBB98 | `.?AVexception@std@@` | `class std::exception` | base class, also catchable |
| 0x81D19E0 | `.?AVtype_info@@` | `class type_info` | RTTI descriptor vtable's own type |

There is no namespace on `lua_exception`: the mangled form has a single `@@` right after the name,
with no `@namespace` segment. It is a global-namespace class, not `RBX::lua_exception`.

Class hierarchy, from CompleteObjectLocator RVA 0x7797720:

    0x07797720  01 00 00 00 00 00 00 00 00 00 00 00 f8 fa 1b 08  |................|
    0x07797730  08 77 79 07 20 77 79 07                          |.wy. wy.|

    signature        = 1 (x64)
    offset           = 0
    cdOffset         = 0
    pTypeDescriptor  = 0x081BFAF8
    pClassDescriptor = 0x07797708
    pSelf            = 0x07797720

Class hierarchy descriptor at 0x7797708: signature 0, attributes 0, numBaseClasses 2,
pBaseClassArray 0x77976C8. Base 0 is `lua_exception` (numContainedBases 1), base 1 is
`std::exception` (numContainedBases 0). So `lua_exception : public std::exception` and nothing else.

## Class layout and behavior from code

These RVAs are in the same image, so they can be re-checked offline.

vtable RVA 0x704C9F0 (the pointer stored in every `lua_exception` instance):

    0x0704c9f0  90 a7 84 58 f6 7f 00 00 30 1a 6d 5a f6 7f 00 00  |...X....0.mZ....|
    0x0704ca00  e0 7b 91 5f f6 7f 00 00                          |.{._....|

    slot 0 = 0x6CA790  std::exception scalar deleting destructor
    slot 1 = 0x2551A30 lua_exception::what() const
    (the third qword is the next object in .rdata, this vtable has two slots)

Constructor RVA 0x2551A10, `lua_exception::lua_exception(lua_State*, int)`:

    *(_OWORD *)(this + 8)  = 0;        // clear the std::exception payload (16 bytes)
    *(_QWORD *)this        = &vtbl;    // 0x704C9F0
    *(_QWORD *)(this + 24) = a2;       // lua_State*
    *(_DWORD *)(this + 32) = a3;       // Lua status

Copy constructor RVA 0x2551BE0 sets the base vtable, calls `_std_exception_copy(src + 8)`, then copies
+0x18 and +0x20. Nothing else is copied, which means the class owns no extra members.

Throw helper RVA 0x2551BB0, the only place that references the ThrowInfo:

    void __noreturn sub_7FF65A6D1BB0(__int64 L, unsigned int status)
    {
        _BYTE pExceptionObject[56];
        sub_7FF65A6D1A10(pExceptionObject, L, status);             // constructor
        CxxThrowException(pExceptionObject, &stru_7FF66024DCB0);  // ThrowInfo 0x80CDCB0
    }

It has 591 call sites in the image, so this is the single funnel for every thrown `lua_exception`,
which is what a VM-wide error path (`lua_error` / `luaD_throw` style) looks like, not a one-off throw.

Destructor, `pmfnUnwind` RVA 0x6CA750:

    *(QWORD*)this = &std::exception::vftable;
    _std_exception_destroy((char*)this + 8);

Nothing beyond the `std::exception` message buffer is released, again confirming no extra owning members.

`what()` RVA 0x2551A30, decoded from the disassembly:

    if (status == 2) {
        // take L->top - 1, convert to string if needed, return the TString payload at +0x18
        // if the value is not convertible, fall through to the canned string
    }
    switch (status) {
      case 2:  return "lua_exception: runtime error";                // RVA 0x72C93C0
      case 3:  return "lua_exception: syntax error";                 // RVA 0x72C93A0
      case 4:  return "lua_exception: not enough memory";            // RVA 0x72C9378
      case 5:  return "lua_exception: error in error handling";      // RVA 0x72C9350
      default: return "lua_exception: unexpected exception status";  // RVA 0x72C9228
    }

Lua status codes are the Lua 5.1 numbering that Luau kept: 2 LUA_ERRRUN, 3 LUA_ERRSYNTAX,
4 LUA_ERRMEM, 5 LUA_ERRERR. A message of `lua_exception: runtime error` means the error object itself
could not be stringified; a normal script error returns the Lua message text.

Field map, all offsets observed in code:

| Offset | Size | Meaning | Evidence |
| --- | --- | --- | --- |
| +0x00 | 8 | vftable 0x704C9F0 | ctor, copy ctor |
| +0x08 | 8 | std::exception message buffer (_Data) | _std_exception_copy, dtor frees it |
| +0x10 | 8 | std::exception message size | zeroed as one OWORD with +0x08 |
| +0x18 | 8 | lua_State* (thread that raised) | what() reads L->top at +0x80, L->global at +0x68 |
| +0x20 | 4 | Lua status int | what() switch, ctor arg 3 |
| +0x24 | 4 | padding | none |

The field area ends at +0x24, so the class needs 0x28 bytes. The compiler reserves 0x38 bytes for the
throw temporary in the helper above, which is frame alignment slack, not an extra member.

## Nearby RTTI objects (window 0x80CCCB0 .. 0x80CECB0)

There are zero TypeDescriptors within 0x1000 of 0x80CDCB0. The nearest descriptor is 0x81BB7E0,
0xEDB30 away, so type_infos are never adjacent to their ThrowInfo in this build. The descriptors for
this EH cluster start around 0x81BExxx and are grouped by module area.

The window does contain 52 ThrowInfo records. Primary (entry 0) type per record, in RVA order:

| ThrowInfo | Catchable types | Primary type |
| --- | --- | --- |
| 0x80CCD88 | 8 | boost clone_impl<error_info_injector<bad_year>> |
| 0x80CCDA8 | 3 | std::future_error |
| 0x80CCE48 | 1 | RBX::AssetsUploadFailureInfo (struct) |
| 0x80CCE68 | 4 | boost::filesystem::filesystem_error |
| 0x80CCED8 | 3 | std::invalid_argument |
| 0x80CCF88 | 3 | RBX::PropertySet::detail::Error (struct) |
| 0x80CCFF8 | 9 | boost clone_impl<error_info_injector<thread_resource_error>> |
| 0x80CD0A0 | 6 | boost clone_impl<error_info_injector<std::bad_alloc>> |
| 0x80CD208 | 8 | boost clone_impl<error_info_injector<bad_weekday>> |
| 0x80CD2E8 | 8 | boost clone_impl<error_info_injector<bad_day_of_year>> |
| 0x80CD318 | 1 | std::exception |
| 0x80CD360 | 7 | boost clone_impl<error_info_injector<std::length_error>> |
| 0x80CD450 | 2 | RBX::AvatarCreationException |
| 0x80CD470 | 9 | boost clone_impl<error_info_injector<std::ios_base::failure>> |
| 0x80CD5E8 | 7 | boost clone_impl<error_info_injector<time_label_invalid>> |
| 0x80CD608 | 7 | boost clone_impl<error_info_injector<ambiguous_result>> |
| 0x80CD6A0 | 8 | boost clone_impl<error_info_injector<bad_adjustment>> |
| 0x80CD7C0 | 8 | boost clone_impl<error_info_injector<bad_offset>> |
| 0x80CD8A8 | 7 | boost clone_impl<error_info_injector<std::out_of_range>> |
| 0x80CD998 | 7 | boost clone_impl<error_info_injector<std::invalid_argument>> |
| 0x80CDA08 | 6 | boost clone_impl<error_info_injector<std::runtime_error>> |
| 0x80CDAB0 | 2 | RBX::network_stream_exception |
| 0x80CDB58 | 3 | fmt::v8::format_error |
| 0x80CDB78 | 3 | boost::system::system_error |
| 0x80CDBC8 | 1 | boost::thread_interrupted |
| 0x80CDC50 | 2 | Luau::ParseError |
| 0x80CDCB0 | 2 | lua_exception (target) |
| 0x80CDD30 | 5 | RBX::Graphics::DeviceD3D11InternalDriverError |
| 0x80CDD50 | 5 | RBX::Graphics::DeviceD3D11RemovedError |
| 0x80CDDE0 | 3 | RBX::Graphics::DeviceError |
| 0x80CDE80 | 5 | RBX::Graphics::BufferD3D11CreateBufferError |
| 0x80CDEC8 | 5 | RBX::Graphics::BufferD3D11CreateShaderResourceViewError |
| 0x80CDEE8 | 5 | RBX::Graphics::BufferD3D11CreateUnorderedAccessViewError |
| 0x80CE058 | 5 | boost clone_impl<unknown_exception> |
| 0x80CE0D0 | 4 | boost clone_impl<std::runtime_error> |
| 0x80CE0F0 | 6 | boost clone_impl<current_exception_std_exception_wrapper<std::bad_exception>> |
| 0x80CE270 | 6 | boost clone_impl<current_exception_std_exception_wrapper<std::bad_alloc>> |
| 0x80CE290 | 6 | boost clone_impl<current_exception_std_exception_wrapper<std::bad_cast>> |
| 0x80CE3C0 | 6 | boost clone_impl<current_exception_std_exception_wrapper<std::bad_typeid>> |
| 0x80CE4C0 | 9 | boost clone_impl<current_exception_std_exception_wrapper<std::ios_base::failure>> |
| 0x80CE4E0 | 6 | boost clone_impl<current_exception_std_exception_wrapper<std::runtime_error>> |
| 0x80CE650 | 7 | boost clone_impl<current_exception_std_exception_wrapper<std::overflow_error>> |
| 0x80CE750 | 7 | boost clone_impl<current_exception_std_exception_wrapper<std::underflow_error>> |
| 0x80CE7B0 | 7 | boost clone_impl<current_exception_std_exception_wrapper<std::out_of_range>> |
| 0x80CE8B0 | 6 | boost clone_impl<current_exception_std_exception_wrapper<std::logic_error>> |
| 0x80CE910 | 7 | boost clone_impl<current_exception_std_exception_wrapper<std::range_error>> |
| 0x80CE9E0 | 7 | boost clone_impl<current_exception_std_exception_wrapper<std::domain_error>> |
| 0x80CEA00 | 7 | boost clone_impl<current_exception_std_exception_wrapper<std::invalid_argument>> |
| 0x80CEB00 | 7 | boost clone_impl<current_exception_std_exception_wrapper<std::length_error>> |
| 0x80CEB88 | 3 | RBX::http_status_error |
| 0x80CEC20 | 3 | boost clone_impl<std::exception> |
| 0x80CEC88 | 5 | boost clone_impl<RBX::http_status_error> |

Two neighbours matter for a mislabelled crash:

- 0x80CDC50 `Luau::ParseError`, only 0x60 before the target. If the failure happened while compiling
  a chunk (loadstring or compile path), that is the type thrown instead.
- Its catchable list is ParseError plus std::exception, so a `catch (std::exception&)` cannot tell
  them apart. Catch `lua_exception` specifically.

TypeDescriptors closest to the target, for reference (all far away):

| RVA | Delta from 0x80CDCB0 | Mangled |
| --- | --- | --- |
| 0x81BB7E0 | 0xEDB30 | `.?AV<lambda_7cb5a29808f999d196bc10f807e9630c>@@` |
| 0x81BB820 | 0xEDB70 | `.?AV<lambda_b943ff42a5d03b5567fa5553ffc36bb6>@@` |
| 0x81BB8E0 | 0xEDC30 | `.?AVuri_exception@services@xbox@@` |
| 0x81BF9A8 | 0xF2CF8 | `.?AVParseError@Luau@@` |
| 0x81BFAF8 | 0xF2E48 | `.?AVlua_exception@@` |

## What this class represents in engine code

`lua_exception` is the Luau error wrapper that carries a Lua error out of the VM and into C++. The
evidence is local and concrete:

- It stores a `lua_State*` and the Lua status, and `what()` reads `L->top`, the `TValue` tag and a
  `TString` payload straight from the VM thread.
- Status values are the Lua 5.1 codes 2, 3, 4, 5, and the canned strings are runtime error, syntax
  error, not enough memory, error in error handling.
- The throw funnels through one 0x25-byte helper with 591 call sites, which is what a VM-wide
  `lua_error` path looks like, not a module-local failure.
- The class is a bare `std::exception` subclass with no extra members. A Byfron capability or
  sandbox rejection would not need a `lua_State*`, and the engine already has dedicated types for
  its own failures (RBX::network_stream_exception, RBX::http_status_error,
  RBX::Graphics::DeviceError and friends).

Practical reading for the failed closure run: the closure ran far enough to raise a Luau error, and
that error crossed an unprotected C++ boundary instead of being caught by a `pcall` or by the
scheduler's error handler. Typical triggers are a C-side call into a closure with no protected frame
(`lua_call` rather than `lua_pcall`), a metamethod or `__index` that errors while the engine is
marshalling a property, or an error inside an error handler (status 5). It is not a capability check
failing, and it is not a Byfron integrity event.

To recover the message for the next live run: catch `lua_exception&` (it is catchable as
`std::exception&` too), and for status 2 read `what()`, which returns the Lua error text. If `what()`
yields a canned string, the error object was not stringifiable and the useful data is already gone.

## Reproduction

Read-only, from the flat dump:

    RVA 0x80CDCB0 : 16 bytes -> ThrowInfo
    dword +0x0C   -> 0x80CDC98
    dword +0x00 at 0x80CDC98 -> n = 2, entries follow
    dword +0x04 at entry[0]  -> 0x81BFAF8 (TypeDescriptor)
    bytes +0x10 at 0x81BFAF8 -> ".?AVlua_exception@@"

All offsets above are RVAs into host-52320-flat.pe and can be read with a plain file read at that
offset. Nothing in this document required a running client.
