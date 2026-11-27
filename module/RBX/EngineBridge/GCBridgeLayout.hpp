#pragma once

// Engine ABI layout for the injected Roblox build (version-2c6fd5e09aaf4cfa).
//
// Offsets were recovered from the flat dump host-52320.pe (image base
// 0x7FF658180000, RVA == file offset) and are documented with their evidence
// in docs/BRIDGE-GC.md. The vendored Luau headers under Dependencies/Luau2 do
// not describe this build for global_State / Proto / Closure, so this header
// deliberately includes nothing from them and works with raw offsets.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gcbridge
{
namespace Off
{
// lua_State. Evidence: index2addr 0x254B780, lua_rawgeti 0x25506C0,
// lua_pushinteger 0x254CBA0, lua_tointeger 0x254C920, luaL_findtable
// 0x2562860, luaD_call frame setup 0x254D090.
constexpr uint32_t LStatus = 0x03;
constexpr uint32_t LMemCat = 0x04;
constexpr uint32_t LGcList = 0x08;
constexpr uint32_t LStackSize = 0x10;
constexpr uint32_t LSizeCi = 0x14;
constexpr uint32_t LNameCall = 0x18;
constexpr uint32_t LBaseCi = 0x20;
constexpr uint32_t LOpenUpval = 0x28;
constexpr uint32_t LNcCalls = 0x30;
constexpr uint32_t LUserData = 0x38;
constexpr uint32_t LGt = 0x50;
constexpr uint32_t LCi = 0x58;
constexpr uint32_t LStackLast = 0x60;
constexpr uint32_t LGlobal = 0x68;
constexpr uint32_t LStack = 0x70;
constexpr uint32_t LBase = 0x78;
constexpr uint32_t LTop = 0x80;

// CallInfo, stride 0x30 (interpreter entry 0x259B710, lua_rawgeti stack
// guard reads ci+0x18 as the frame top).
constexpr uint32_t CiProto = 0x00;
constexpr uint32_t CiFunc = 0x08;
constexpr uint32_t CiBase = 0x10;
constexpr uint32_t CiTop = 0x18;
constexpr uint32_t CiSavedPc = 0x20;
constexpr uint32_t CiNResults = 0x24;
constexpr uint32_t CiFlags = 0x2C;

// global_State.
// 0x10/0x18/0x1C: string table hash pointer, nuse, size (luaS_newlstr inlined
// in luaL_register 0x255FF60: hash & (size-1), nuse++).
// 0x20/0x28: allocator and its userdata (luaL_findtable 0x2562860, newpage
// 0x25A8E40).
// 0x30/0x38: GCthreshold and totalbytes (luaL_register closure loop 0x2561330,
// luaC_step 0x2575E10).
// 0x1A8: all-GCO page list head. Proven by the atomic tail of 0x2575370:
// [global+0x300] = [global+0x1A8], which is gc.cpp "sweepgcopage = allgcopages".
// 0x4B0/0x5F8: the same pair for the cage heap ([0x5F8] = [0x4B0]).
// 0x618: registry TValue (index2addr case -10000 returns global+1560;
// luaL_findtable resolves "_LOADED" through it).
// 0x4C48: direct registry table pointer read by lua_rawgeti 0x25506C0. Both
// slots are probed at runtime, see RegistryTable().
constexpr uint32_t GStrHash = 0x10;
constexpr uint32_t GStrNUse = 0x18;
constexpr uint32_t GStrSize = 0x1C;
constexpr uint32_t GFrealloc = 0x20;
constexpr uint32_t GUd = 0x28;
constexpr uint32_t GThreshold = 0x30;
constexpr uint32_t GTotalBytes = 0x38;
constexpr uint32_t GGray = 0x40;
constexpr uint32_t GWeak = 0x48;
constexpr uint32_t GGrayAgain = 0x50;
constexpr uint32_t GCurrentWhite = 0x58;
constexpr uint32_t GGcStopped = 0x59;
constexpr uint32_t GGcState = 0x5A;
constexpr uint32_t GGcGoal = 0x5C;
constexpr uint32_t GGcStepMul = 0x60;
constexpr uint32_t GGcStepSize = 0x64;
constexpr uint32_t GAllGcPages = 0x1A8;
constexpr uint32_t GFreeGcPages = 0x1B0;
constexpr uint32_t GSweepGcPages = 0x300;
constexpr uint32_t GRegistryCache = 0x4C48;
constexpr uint32_t GAllGcPagesCage = 0x4B0;
constexpr uint32_t GSweepGcPagesCage = 0x5F8;
constexpr uint32_t GPseudoTemp = 0x608;
constexpr uint32_t GRegistry = 0x618;
constexpr uint32_t GCbAllocateGco = 0x668;
constexpr uint32_t GMainThread = 0x752;

// lua_Page. newpage 0x25A8E40 stores pageSize at +0x20, blockSize at +0x24,
// freeList at +0x28, freeNext at +0x30, busyBlocks at +0x34, and links the
// page into the given list through +0x00/+0x08. The per-class free list uses
// +0x10/+0x18. luaM_getpagewalkinfo semantics put block data at +0x40.
constexpr uint32_t PageListPrev = 0x00;
constexpr uint32_t PageListNext = 0x08;
constexpr uint32_t PagePrev = 0x10;
constexpr uint32_t PageNext = 0x18;
constexpr uint32_t PageSize = 0x20;
constexpr uint32_t PageBlockSize = 0x24;
constexpr uint32_t PageFreeList = 0x28;
constexpr uint32_t PageFreeNext = 0x30;
constexpr uint32_t PageBusyBlocks = 0x34;
constexpr uint32_t PageData = 0x40;

// LuaTable. Evidence: table branch of lua_rawgeti 0x25506C0 (sizearray at +8,
// array at +0x20, node at +0x28, lsizenode at +4) and the table mark path in
// 0x2573670 / 0x2575370.
constexpr uint32_t TableGcList = 0x18;
constexpr uint32_t TableArray = 0x20;
constexpr uint32_t TableNode = 0x28;
constexpr uint32_t TableSizeArray = 0x08;
constexpr uint32_t TableLsizenode = 0x04;

// Proto. Evidence: bytecode deserializer 0x25781D0 and interpreter 0x259B710,
// collected in docs/PROTO-LAYOUT.md.
constexpr uint32_t ProtoMaxStackSize = 0x03;
constexpr uint32_t ProtoNumParams = 0x04;
constexpr uint32_t ProtoIsVararg = 0x05;
constexpr uint32_t ProtoFlags = 0x06;
constexpr uint32_t ProtoNups = 0x07;
constexpr uint32_t ProtoUpvalueNames = 0x10;
constexpr uint32_t ProtoDebugName = 0x18;
constexpr uint32_t ProtoCodeEntry = 0x20;
constexpr uint32_t ProtoSource = 0x40;
constexpr uint32_t ProtoChildren = 0x50;
constexpr uint32_t ProtoConstants = 0x70;
constexpr uint32_t ProtoCode = 0x78;
constexpr uint32_t ProtoLineDefined = 0xA8;
constexpr uint32_t ProtoSizeCode = 0xAC;
constexpr uint32_t ProtoSizeUpvalues = 0xB4;
constexpr uint32_t ProtoSizeK = 0xB8;

// Closure. Evidence: mark case 7 in 0x2573670 (env +0x10, l.p/debugname +0x18,
// uprefs +0x20, c.upvals +0x30, isC +6, nupvalues +4) and the C closure build
// inside luaL_register 0x255FF60.
constexpr uint32_t ClosureNupvalues = 0x04;
constexpr uint32_t ClosureStackSize = 0x05;
constexpr uint32_t ClosureIsC = 0x06;
constexpr uint32_t ClosureGcList = 0x08;
constexpr uint32_t ClosureEnv = 0x10;
constexpr uint32_t ClosureProtoOrDebugName = 0x18;
constexpr uint32_t ClosureUpRefsOrCont = 0x20;
constexpr uint32_t ClosureCFunc = 0x28;
constexpr uint32_t ClosureCUpvals = 0x30;

// TString. Evidence: string build inside luaL_register 0x255FF60 writes tt=5
// at +1, the encoded hash at +0x10, length at +0x14, bytes at +0x18.
constexpr uint32_t StringNext = 0x08;
constexpr uint32_t StringHash = 0x10;
constexpr uint32_t StringLen = 0x14;
constexpr uint32_t StringData = 0x18;

// UpVal. Luau layout: 4 byte header, markedopen, pad, TValue* v at +8, union
// value at +0x10. The bridge treats a missing/unreadable v pointer as "the
// upref TValue is the value", which is the engine's own fallback in
// aux_upvalue.
constexpr uint32_t UpValValuePtr = 0x08;
constexpr uint32_t UpValValue = 0x10;
} // namespace Off

// Engine RVAs, relative to the host image base.
constexpr uint32_t RvaLuaLRegister = 0x255FF60;
constexpr uint32_t RvaLuaLFindTable = 0x2562860;
constexpr uint32_t RvaPushVfString = 0x2584460;
constexpr uint32_t RvaPushInteger = 0x254CBA0;
constexpr uint32_t RvaGrowStack = 0x254B930;
constexpr uint32_t RvaVSetTable = 0x256DE10;
constexpr uint32_t RvaVGetTable = 0x256CF00;
constexpr uint32_t RvaDummyNode = 0x67C4778;

// GCObject / TValue tags. 0..12 are the classic Luau order; 13 (upvalue) and
// 14 (proto) are confirmed by the GC mark switch at 0x2573670 (cases 6, 7, 9,
// 11, 12, 14) and by the deserializer writing 14 into Proto+1.
enum Type : uint32_t
{
    TypeNil = 0,
    TypeBoolean = 1,
    TypeLightUserdata = 2,
    TypeNumber = 3,
    TypeVector = 4,
    TypeString = 5,
    TypeTable = 6,
    TypeFunction = 7,
    TypeUserdata = 8,
    TypeThread = 9,
    TypeBuffer = 10,
    TypeClass = 11,
    TypeObject = 12,
    TypeUpvalue = 13,
    TypeProto = 14,
};

struct TValue
{
    uint64_t value;
    uint32_t extra;
    uint32_t tt;
};
static_assert(sizeof(TValue) == 16, "engine TValue must stay 16 bytes");

// A table node is a value followed by a key. The key tag shares its dword with
// the 28 bit chain offset, so mask it with 0x0F before comparing.
struct Node
{
    TValue value;
    TValue key;
};
static_assert(sizeof(Node) == 32, "engine LuaNode must stay 32 bytes");

struct Page
{
    Page* listprev;
    Page* listnext;
    Page* prev;
    Page* next;
    int32_t pageSize;
    int32_t blockSize;
    void* freeList;
    int32_t freeNext;
    int32_t busyBlocks;
    uint8_t padding[8];
    uint8_t data[1];
};
static_assert(offsetof(Page, listnext) == 0x08, "page list link moved");
static_assert(offsetof(Page, pageSize) == 0x20, "page size moved");
static_assert(offsetof(Page, blockSize) == 0x24, "page block size moved");
static_assert(offsetof(Page, freeList) == 0x28, "page free list moved");
static_assert(offsetof(Page, freeNext) == 0x30, "page free next moved");
static_assert(offsetof(Page, busyBlocks) == 0x34, "page busy blocks moved");
static_assert(offsetof(Page, data) == 0x40, "page data moved");

template <typename T>
inline T Load(const void* base, uintptr_t offset)
{
    T value;
    std::memcpy(&value, static_cast<const uint8_t*>(base) + offset, sizeof(T));
    return value;
}

template <typename T>
inline void Store(void* base, uintptr_t offset, const T& value)
{
    std::memcpy(static_cast<uint8_t*>(base) + offset, &value, sizeof(T));
}

inline TValue LoadTValue(const void* address)
{
    TValue value;
    std::memcpy(&value, address, sizeof(TValue));
    return value;
}

inline void StoreTValue(void* address, const TValue& value)
{
    std::memcpy(address, &value, sizeof(TValue));
}

inline TValue MakeNil()
{
    TValue value = {};
    return value;
}

inline TValue MakeBoolean(bool state)
{
    TValue value = {};
    value.value = state ? 1u : 0u;
    value.tt = TypeBoolean;
    return value;
}

inline TValue MakeNumber(double number)
{
    TValue value = {};
    std::memcpy(&value.value, &number, sizeof(double));
    value.tt = TypeNumber;
    return value;
}

inline TValue MakeObject(uint32_t tag, const void* object)
{
    TValue value = {};
    value.value = reinterpret_cast<uint64_t>(object);
    value.tt = tag;
    return value;
}

inline uint8_t ObjectTag(const void* gcobject)
{
    return Load<uint8_t>(gcobject, 1);
}

inline bool IsTruthy(const TValue& value)
{
    if (value.tt == TypeNil)
        return false;
    if (value.tt == TypeBoolean)
        return value.value != 0;
    return true;
}

inline const char* TypeName(uint32_t tag)
{
    switch (tag)
    {
    case TypeNil: return "nil";
    case TypeBoolean: return "boolean";
    case TypeLightUserdata: return "lightuserdata";
    case TypeNumber: return "number";
    case TypeVector: return "vector";
    case TypeString: return "string";
    case TypeTable: return "table";
    case TypeFunction: return "function";
    case TypeUserdata: return "userdata";
    case TypeThread: return "thread";
    case TypeBuffer: return "buffer";
    case TypeClass: return "class";
    case TypeObject: return "object";
    case TypeUpvalue: return "upvalue";
    case TypeProto: return "proto";
    default: return "unknown";
    }
}
} // namespace gcbridge
