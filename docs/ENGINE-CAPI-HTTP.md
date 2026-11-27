# Engine Lua C API and HttpService gate

Offline RE pass against the flat dump only. No live client was started, no engine code was
executed from this pass, and nothing from the leaked paste tree was run.

## Inputs

| Item | Value |
| --- | --- |
| Dump | <home>\AppData\Local\Temp\executor-dump\host-52320.pe |
| Size | 154,566,656 bytes (0x9368000) |
| Image base | 0x7FF658180000 |
| Mapping | flat: file offset == RVA for every section |
| Build | version-2c6fd5e09aaf4cfa |
| Luau source reference | module/Dependencies/Luau2 (Luau 737, with Roblox integration) |
| IDA database | host-52320-flat.pe, base 0x7FF658180000 |

Every RVA below is address minus 0x7FF658180000. The .text range is 0x1000..0x643638C.

---

# Part 1: Lua C API entry points

## 1.1 How the engine registers C libraries (the anchor chain)

The engine keeps classic luaL_Reg arrays in .rdata: 16 byte entries,
{const char* name; lua_CFunction func;}.

Base library table, starting at RVA 0x6A9D3D0:

~~~
0x6A9D3D0 "assert"   -> 0x58Dxxxx   0x6A9D3E0 "error"    -> 0x58Dxxxx
0x6A9D3F0 "gcinfo"   -> 0x58Dxxxx   0x6A9D400 "getfenv"  -> 0x58Dxxxx
0x6A9D430 "newproxy" -> 0x58Dxxxx   0x6A9D460 "rawget"   -> 0x58Dxxxx
... terminated by a null name pointer
~~~

String library table, starting at RVA 0x6A9D5F0 (verified entry by entry):

~~~
0x6A9D5F0 "byte"    -> 0x58D6E60   0x6A9D600 "char"     -> 0x58D70F0
0x6A9D610 "find"    -> 0x58D97A0   0x6A9D620 "format"   -> 0x58D5FF0
0x6A9D630 "gmatch"  -> 0x58D9AD0   0x6A9D640 "gsub"     -> 0x58D5B620
0x6A9D650 "len"     -> 0x58D4B60   0x6A9D660 "lower"    -> 0x58D6180
0x6A9D670 "match"   -> 0x58D97B0   0x6A9D680 "rep"      -> 0x58D6440
0x6A9D690 "reverse" -> 0x58D6030   0x6A9D6A0 "sub"      -> 0x58D4C10
0x6A9D6B0 "upper"   -> 0x58D62E0   0x6A9D6C0 "split"    -> 0x58D5C580
0x6A9D6D0 "pack"    -> 0x58D6110   0x6A9D6E0 "packsize" -> 0x58D61A80
0x6A9D6F0 "unpack"  -> 0x58D61DF0  0x6A9D700 null terminator
~~~

The only xref to the string table is 0x58E58B6 inside luaopen_string at RVA 0x58E58B0:

~~~
0x58E58B0 push rbx
0x58E58B6 lea  r8,  [0x6A9D5F0]     ; "byte" reg table
0x58E58C0 lea  rdx, "string"
0x58E58C7 call 0x255FF60            ; luaL_register(L, "string", regs)
~~~

That callee, RVA 0x255FF60, is the engine's luaL_register and it is the single most
useful entry point in this build. It is not a thin wrapper: whole-program optimization
(LTCG) inlined the entire registration path into it, including lua_pushcclosurek and
lua_setfield. Confirmed by decompilation and by the call shape:

~~~
luaL_register(L, "string", regs):
    luaL_findtable(L, LUA_REGISTRYINDEX /*-10000*/, "_LOADED", 1)  -> call 0x2562860
    lua_getfield(L, -1, libname)                                   (inlined)
    luaL_findtable(L, LUA_GLOBALSINDEX, libname, libsize(l))       (inlined)
    for each l->name:
        lua_pushcclosurek(L, l->func, l->name, 0, NULL)            (inlined, 0x2561330)
        lua_setfield(L, -2, l->name)                               (inlined, 0x2562760)
~~~

## 1.2 The per-entry closure push (canonical inlined lua_pushcclosurek)

The loop head is at RVA 0x2561330. It reads the user function pointer from l->func
(second qword of the luaL_Reg entry) and builds a CClosure. Verified sequence:

~~~
0x2561330 mov  rcx, [r14+68h]        ; g = L->global
0x2561334 mov  r12, [r8+8]           ; fn = l->func
0x2561338 mov  rax, [rcx+30h]        ; g->GCthreshold
0x256133c cmp  [rcx+38h], rax        ; g->totalbytes
0x2561340 jb   short 0x256134C
0x2561347 call 0x2575E10             ; luaC_step(L, 1), GC check
0x256134c movzx eax, byte [r14]      ; L->status, thread barrier
0x2561369 mov  rax, [r14+58h]        ; L->ci
0x2561374 add  rcx, 10h              ; L->top + 1 slot
0x2561386 call 0x254B930             ; luaD_growstack / ensure stack
0x25613ee call 0x25A96D0             ; luaM_newgco(Closure) style allocation
0x256148b add  qword [rbx+38h], 30h  ; account 0x30 bytes (CClosure, no upvalues)
0x25614da mov  byte [r13+1], 7       ; cl->tt = LUA_TFUNCTION
0x25614e8 mov  [r13+28h], r12        ; cl->c.f = fn
0x25614f8 mov  qword [r13+18h], 0    ; cl->c.debugname = NULL
0x2561503 mov  dword [r13+3], 0x1000014 ; preload/stacksize/isC, isC at +6
0x256150b mov  [r13+10h], rsi        ; cl->env = current env
0x2561518+                           ; strlen(l->name) then intern debugname
~~~

Resulting object layout for C closures, matching the Luau 737 headers in
module/Dependencies/Luau2/VM/src/lobject.h and the live measurements in docs/OFFSETS.md:

| Offset | Field |
| --- | --- |
| +0x01 | tt = 7 (LUA_TFUNCTION) |
| +0x04 | nupvalues |
| +0x06 | isC = 1 |
| +0x08 | gclist |
| +0x10 | env (LuaTable*) |
| +0x18 | c.debugname (TString*) |
| +0x20 | c.cont (lua_Continuation) |
| +0x28 | c.f (lua_CFunction) |
| +0x30 | c.upvals[] (TValue, 16 bytes each) |
| size | 0x30 + 16 * nupvalues |

## 1.3 What exists and what does not

The build is LTCG. Small Lua C API wrappers were inlined at every call site, and the
out-of-line copies were dead-stripped by /OPT:REF. Evidence: in the whole 100 MB image
there is no small function that both resolves its argument through index2addr 0x254B780
and calls luaV_settable 0x256DE10 or luaV_gettable 0x256CF00; every such site sits inside
a composite that also does unrelated work (luaL_register, luaL_newmetatable, engine
binding blobs). luaD_call 0x254D090 has a single direct caller (0x30EC4A0), which fits
the same picture of aggressive whole-program inlining.

The six functions named in the task have NO standalone callable entry in this image.

Verified callable entries:

| RVA | Identity | Signature / behaviour | Evidence | Confidence |
| --- | --- | --- | --- | --- |
| 0x255FF60 | luaL_register | void (lua_State* L, const char* libname, const luaL_Reg* l) | called by luaopen_string 0x58E58B0 with (L,string,0x6A9D5F0); body calls luaL_findtable(L,-10000,_LOADED,1) | high |
| 0x2562860 | luaL_findtable | const char* (L, int idx, const char* fname, int szhint) | called at 0x255FFD3 as (L,0xFFFFD8F0,_LOADED,1); splits on dot and creates tables | high |
| 0x256CF00 | luaV_gettable | void (L, const TValue* t, TValue* key, StkId res) | called at 0x255D1AA with (L,table,&key(tt=5),L->top), then top += 16 | high |
| 0x256DE10 | luaV_settable | void (L, const TValue* t, TValue* key, StkId val) | called at 0x255DDBC with (L,table,&key(tt=5),L->top-16), then top -= 16 | high |
| 0x254D090 | luaD_call | void (L, StkId func, int nresults) | prior live verification plus dump match | high |
| 0x254DA60 | luaD_pcall | int (L, pfunc, ud, oldtop, ef) | prior docs | medium |
| 0x2551BB0 | luaD_throw | void (L, int errcode) | prior docs, 591 callers | high |
| 0x254B930 | luaD_growstack / ensure stack | int (L, int n) | called as (L,1) after top+16 > stack_last | high |
| 0x2575E10 | luaC_step | void (L, int) | called after GCthreshold compare | high |
| 0x2584460 | luaO_pushvfstring | const char* (L, const char* fmt, va_list) | called by luaL_error 0x254CDB0; builds and pushes a TString (site 0x25847F4) | high |
| 0x254B780 | index2addr helper | TValue* (L, int idx) | resolves pseudo-indices -10000..-10002 | high |
| 0x254CBA0 | lua_pushinteger | pushes tt=3 double | body verified | high |
| 0x254CE10 | lua_pushlightuserdata | pushes tt=2 | body verified | high |
| 0x254CE90 | lua_pushthread | pushes tt=9, returns mainthread == L | body verified | high |
| 0x254CB40 | lua_tothread | returns thread ptr for tt=9 | body verified | high |
| 0x254CA60 | lua_touserdatatagged | returns udata data for tt=8 with matching tag | body verified | high |
| 0x254C920 | lua_tointeger | number or numeric string to int | body verified | high |
| 0x254CF30 | lua_getfenv | pushes env of function or thread | body verified | high |
| 0x254CFF0 | lua_setfenv | sets env, returns bool | body verified | high |
| 0x254C110 | lua_xmove | moves n values between threads | body verified | high |
| 0x254C200 | lua_insert-like value copy | copies one TValue across threads | body verified | medium |
| 0x254C320 | lua_remove-like | index2addr plus shift | body verified | medium |
| 0x25506C0 | lua_rawgeti | pushes t[n] for integer n | body verified | high |
| 0x2550AE0 | lua_newthread-like | allocates a new thread | body verified | medium |
| 0x254EA20 | lua_resume-like | resume with protected call | body verified | medium |

The six requested names, with their closest surviving code:

| Requested | Status | Closest code |
| --- | --- | --- |
| lua_pushcclosure / lua_pushcclosurek | no standalone entry | inlined sequence at 0x2561330 inside luaL_register; full closure creation 0x2561330..0x2561530 |
| lua_setfield | no standalone entry | inlined at luaL_register loop tail 0x2562760..0x2562776 (luaV_settable 0x256DE10 then top -= 16); a variant exists at 0x255DDBC |
| lua_getfield | no standalone entry | inlined inside luaL_register's _LOADED lookup and inside luaL_findtable 0x2562860 (calls luaV_gettable 0x256CF00) |
| lua_setglobal | no standalone entry | luaL_register reaches it through luaL_findtable(L, LUA_GLOBALSINDEX, libname, size) and the field set |
| lua_tolstring | no standalone entry | manual access is safe: tt==5, TString+0x14 len, TString+0x18 data |
| lua_pushlstring | no standalone entry | creation is inlined everywhere (site 0x25602ED in luaL_register); use luaO_pushvfstring 0x2584460 for text |

Do not spend time pattern-scanning for those six entry points in this build. They are
not there. Use 0x255FF60 as the registration vehicle instead: it does the closure, the
debugname, the field set and the global table in one engine-owned call.

## 1.4 Registering our own C functions in the engine env

The engine calls any lua_CFunction with the standard ABI: int f(lua_State* L),
arguments on the Lua stack, return count in eax. The only thing we lack is the C API
to read and write values, and that is replaceable with the documented layouts.

### Step 1: declare the bridge

~~~cpp
using lua_State = void;
using lua_CFunction = int (*)(lua_State*);

struct luaL_Reg {
    const char* name;
    lua_CFunction func;
};

using LuaLRegisterFn   = void (*)(lua_State* L, const char* libname, const luaL_Reg* l);
using LuaPushVfStringFn = const char* (*)(lua_State* L, const char* fmt, ...);
using LuaGrowStackFn   = int (*)(lua_State* L, int n);

static constexpr uintptr_t kLuaLRegister    = 0x255FF60;
static constexpr uintptr_t kLuaPushVfString = 0x2584460;
static constexpr uintptr_t kLuaGrowStack    = 0x254B930;
~~~

### Step 2: value helpers from the verified layouts

lua_State: stack 0x70, base 0x78, top 0x80, gt 0x50, global 0x68 (docs/OFFSETS.md).
TValue: value 0x00, extra 0x08, tt 0x0C. TString: len 0x14, data 0x18.
Arg 1 is at base + 16, arg n at base + 16*n.

~~~cpp
struct TValue { uint64_t value; uint32_t extra; uint32_t tt; };

static inline uintptr_t LTop(lua_State* L)  { return *(uintptr_t*)((char*)L + 0x80); }
static inline uintptr_t LBase(lua_State* L) { return *(uintptr_t*)((char*)L + 0x78); }
static inline TValue* Arg(lua_State* L, int i)
{
    return (TValue*)(LBase(L) + 16 * (uintptr_t)i);
}

static inline const char* ArgString(lua_State* L, int i, size_t* len)
{
    TValue* v = Arg(L, i);
    if (v->tt != 5) { if (len) *len = 0; return nullptr; }
    char* ts = (char*)v->value;
    *len = *(uint32_t*)(ts + 0x14);
    return ts + 0x18;
}
~~~

### Step 3: push a result string

There is no lua_pushlstring, but 0x2584460 is luaO_pushvfstring and it pushes the
formatted string. Text results:

~~~cpp
auto pushvf = (LuaPushVfStringFn)(base + kLuaPushVfString);
pushvf(L, "%s", text);           // pushes one string
return 1;
~~~

Binary results with embedded NULs: build a format of n percent-c specifiers and a
va_list of n 8-byte slots, then call 0x2584460 once. This relies on the percent-c case
appending raw bytes (verify on the first live run). If that is not acceptable, return a
byte table and rebuild in Lua with string.char in chunks.

Stack safety: before pushing, make sure top + 16 <= stack_last. 0x254B930 already
performs exactly that comparison and grows the stack; call it with n = slots needed.

### Step 4: register the table

~~~cpp
static const luaL_Reg kExecutorLib[] = {
    { "HttpGet",   HttpGet   },
    { "writefile", WriteFile },
    { "readfile",  ReadFile  },
    { "base64_encode", B64Encode },
    { nullptr, nullptr },
};

((LuaLRegisterFn)(base + kLuaLRegister))(L, "executor", kExecutorLib);
~~~

What the engine does inside 0x255FF60, in order: luaL_findtable(L, -10000, _LOADED, 1),
lookup or creation of the globals entry executor via luaL_findtable(L,
LUA_GLOBALSINDEX, executor, count), then for each entry a CClosure is allocated (size
0x30), tt set to 7, isC set, env copied from the current function, the debugname
interned from l->name, the field set with luaV_settable, and finally the _LOADED entry
is written. The call returns void. The table is a global, not a bare function:
executor.HttpGet(...).

### Step 5: alias to bare globals (optional)

Run a small boot chunk in the engine VM through the already-proven path (loader
0x4123AB0 plus luaD_call 0x254D090) with:

~~~lua
HttpGet   = executor.HttpGet
writefile = executor.writefile
readfile  = executor.readfile
~~~

Do it once per lua_State, after the registration call, on the same thread.

### Step 6: calling convention pitfalls

- The engine's lua_State is not our IsoVM state. Never pass one to the other.
- A lua_CFunction must not throw C++ through the engine; use luaD_throw (0x2551BB0) or
  catch and return an error string.
- Push values only on the current thread's stack; for cross-thread work use the engine
  scheduler (task.defer) and re-enter on the right thread.
- Caching TValue pointers across allocations is unsafe; the GC can move nothing but can
  collect values that are no longer on a stack.

---

# Part 2: the client HTTP gate

## 2.1 The function

The message comes from RVA 0x3B51940, a 0xE27 byte internal request worker:

~~~
sub_7FF65BCD1940(void* self /*r14*/, std::string* url, Response* out)
~~~

Five in-image callers, one per public request form: 0x3B5A20B, 0x3B5B2F8, 0x3B64280,
0x3B6536C, 0x3B67B88.

Order of checks inside it:

1. URL empty / too long / not http, private-IP filter (FFlag gated).
2. Game server check at 0x3B51C34:

~~~
0x3B51C34 call 0x40625D0        ; GetDataModel(self)
0x3B51C41 cmp  dword [rax+0A44h], 0
0x3B51C48 jz   0x3B51CBD        ; flag clear, continue to HTTP enable check
0x3B51C57 cmp  dword [rax+980h], 1
0x3B51C5E jz   0x3B51CBD
      -> builds "Http requests can only be executed by game server"
~~~

3. HttpEnabled check at 0x3B51CBD:

~~~
0x3B51CBD 41 80 BE A8 00 00 00 00   cmp byte ptr [r14+0A8h], 0
0x3B51CC5 0F 85 0F 03 00 00         jnz 0x3B51FDA      ; enabled path
0x3B51CCB 41 80 BE 10 01 00 00 00   cmp byte ptr [r14+110h], 0
0x3B51CD3 0F 85 87 02 00 00         jnz 0x3B51F60      ; already warned, throw
0x3B51CD9 41 C6 86 10 01 00 00 01   mov byte ptr [r14+110h], 1   ; warn once
      -> logs "Go to Experience Settings and turn on Allow HTTP requests."
      -> throws "HTTP requests are not enabled. Enable via Experience Settings"
~~~

So the real flag is HttpService + 0xA8 (168). +0x110 (272) is only the 'warning already
logged' latch. The NOP at 0x3B51CD3 therefore only suppressed the advice text; the
request still threw, and the Lua property still read false. That is exactly why the
client kept reporting disabled.

## 2.2 Where +0xA8 comes from

The class is HttpService. The field is confirmed three ways:

- Constructor 0x3B51330 sets both bytes on a new instance:

~~~
0x3B513DE c6 87 A8 00 00 00 00   mov byte ptr [rdi+0A8h], 0
0x3B51488 44 88 A7 10 01 00 00   mov byte ptr [rdi+110h], r12b   ; r12 = 0
~~~

  The constructor writes the name string "HttpService" later in the same function.

- Getter RVA 0xA92000 (8 bytes, 0F B6 81 A8 00 00 00 C3):

~~~
__int64 get_HttpEnabled(__int64 a1) { return *(unsigned __int8*)(a1 + 168); }
~~~

  Registered at 0x360360 inside sub_7FF6584E0330 as the GetHttpEnabled member.

- Setter RVA 0xB7FDD0, registered at 0x3615B0 inside sub_7FF6584E15B0 together with
  DWORD2(v11) = 168. Its body is the generic property setter: notify, then *a1 = value
  where a1 is instance+0xA8.

- The property descriptor is registered in static init sub_7FF6584E2AB0 (RVA 0x362AB0)
  as (HttpEnabled, Data) into the descriptor object at 0x606E8A20, id 1617857056
  (0x606E8A20). This is the only reference to the standalone HttpEnabled string in the
  image besides the member list at 0x6EB7908.

### Where it is set from experience settings

The place setting (Allow HTTP requests in Experience Settings) is applied on the server
through the reflection property system: it reaches HttpService through the property
descriptor 0x606E8A20 and the registered setter 0xB7FDD0. In this client image:

- the constructor is the only direct in-image write site for HttpService+0xA8;
- the setter 0xB7FDD0 has no direct callers: it is registered as a callback and invoked
  only through the descriptor;
- no code in the image references the descriptor address 0x606E8A20, its id 0x606E8A20,
  or the property name HttpEnabled outside the registration and the member list.

That is consistent with the known behaviour: HttpService requests are a server-side
privilege. The client constructs HttpService with HttpEnabled=false, never receives the
place setting for it, and the request worker is also gated by the explicit game-server
check above. Client-side HttpService is blocked by design, not by a stray branch.

Verdict: there is no experience setting that enables HttpService on a client. The only
way to make GetAsync work in the client is to set the flag yourself (or patch the gate),
and even then the game-server check at 0x3B51C34 can still reject the call depending on
the DataModel flags at +0xA44 / +0x980.

## 2.3 Enable recipe

### A. One-byte data patch (preferred, no code patch)

Find the HttpService instance and write 1 to instance+0xA8. This makes the gate pass
and makes the Lua property HttpEnabled report true, because 0xA92000 reads the same
byte.

~~~cpp
const uintptr_t FakeDataModelPtr = 0x8E16368;   // docs/OFFSETS.md
auto fake = *(uintptr_t*)(base + FakeDataModelPtr);
auto real = *(uintptr_t*)(fake + 0x1F8);         // RealDataModel
// walk the DataModel children (existing tree walker) to the child whose class name is
// "HttpService", then:
*(uint8_t*)(httpService + 0xA8) = 1;
~~~

Property read then returns true, and the next GetAsync falls into the enabled path at
0x3B51FDA.

### B. Code patch (equivalent, but the Lua property still reads false)

Force the enabled branch at 0x3B51CC5. Six bytes, jnz rel32 to jmp rel32 plus nop:

~~~
file offset 0x3B51CC5: 0F 85 0F 03 00 00
patched:               E9 10 03 00 00 90     ; jmp 0x3B51FDA, pad with 90
~~~

One-byte variant at the compare immediate:

~~~
file offset 0x3B51CC4: 00 -> 01    ; cmp byte [r14+0A8h], 1  => jnz taken when flag is 0
~~~

Use B only if you also patch the getter 0xA92000 (C3 -> B0 01 C3, mov al,1; ret) so the
property matches; otherwise scripts still see HttpEnabled == false and will not call
GetAsync.

### C. If the game-server check fires

The check only runs when [DataModel+0xA44] != 0. On a client that is normally 0, which
is why the observed error was disabled and not only-game-server. If it does fire, patch
0x3B51C48 (jz 0x3B51CBD) to an unconditional jmp 0x3B51CBD (2 bytes EB xx), or patch
the 0x3B51C57 compare. Do not touch 0x3B51CD3 again: it is the warn latch.

## 2.4 The alternative that does not depend on HttpService

Even with A, the request still runs through the engine HTTP stack, subject to the
private IP filter, the URL scheme checks and any future gate. For a reliable executor
surface, do the HTTP in our own C closure and never touch HttpService:

1. Register executor.HttpGet through luaL_register 0x255FF60 (Part 1, step 4).
2. Inside it, read the URL with the TValue helpers, call WinHTTP (the module already
   does this in IsoVM, iso/iso.cpp), and push the body with luaO_pushvfstring 0x2584460.
3. Return status, headers and body as a table, or a single body string plus an error
   string on failure.

This is also the only route that works for file I/O, base64 and hashing: those have no
engine implementation to enable in the first place.

---

# Limits of this pass

- No live client: the flag write and the patches were not executed. Every claim above is
  static, from the dump, plus prior live measurements recorded in docs/OFFSETS.md.
- The 'no standalone lua_pushcclosurek' claim is a negative claim. It is supported by
  LTCG dead-stripping, a single caller of luaD_call in the whole image, and the complete
  absence of a small 5-argument closure builder. Before repeating the search in a future
  build, re-run the closure-init scan for a store to cl+0x28 from l->func followed by a
  tt=7 push; if a small function shows up, use it.
- The percent-c string trick for binary results is designed from the Luau 737 formatter
  but not executed here.
- IDA merged many Luau bodies into 0x1000..0x5000 byte chunks in this image. Recovering
  exact source-level boundaries would need a fresh IDA analysis pass that creates
  functions at every prologue (push/sub rsp / mov [rsp+8]) inside those chunks.
