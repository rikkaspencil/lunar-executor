#include "GCBridgeRuntime.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gcbridge
{
namespace
{
LuaApi ResolveApi()
{
    LuaApi api = {};
    uint8_t* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    if (!base)
        return api;

    api.ImageBase = base;
    api.LuaLRegister = reinterpret_cast<void (*)(void*, const char*, const void*)>(base + RvaLuaLRegister);
    api.LuaLFindTable = reinterpret_cast<const char* (*)(void*, int, const char*, int)>(base + RvaLuaLFindTable);
    api.PushVfString = reinterpret_cast<const char* (*)(void*, const char*, va_list)>(base + RvaPushVfString);
    api.PushInteger = reinterpret_cast<void (*)(void*, int)>(base + RvaPushInteger);
    api.GrowStack = reinterpret_cast<int (*)(void*, int)>(base + RvaGrowStack);
    api.VSetTable = reinterpret_cast<void (*)(void*, const TValue*, TValue*, TValue*)>(base + RvaVSetTable);
    api.Ready = true;
    return api;
}

void* DummyNode()
{
    LuaApi& api = Api();
    if (!api.Ready)
        return nullptr;
    return api.ImageBase + RvaDummyNode;
}

const char* PushVfStringVa(void* L, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    const char* result = Api().PushVfString(L, format, args);
    va_end(args);
    return result;
}

// Walks the node array of a table. The callback receives each occupied node.
typedef bool (*NodeVisitor)(void* context, Node* node);

bool VisitNodes(void* table, NodeVisitor visitor, void* context)
{
    if (!table || !visitor)
        return false;
    if (!ProbeRead(table, 0x30))
        return false;

    const uint8_t lsizenode = Load<uint8_t>(table, Off::TableLsizenode);
    void* node = reinterpret_cast<void*>(Load<uintptr_t>(table, Off::TableNode));
    if (lsizenode == 0 || lsizenode > 27 || !node)
        return false;
    if (node == DummyNode())
        return false;

    const uint32_t count = 1u << lsizenode;
    if (!ProbeRead(node, static_cast<size_t>(count) * sizeof(Node)))
        return false;

    for (uint32_t i = 0; i < count; ++i)
    {
        Node* entry = reinterpret_cast<Node*>(reinterpret_cast<uint8_t*>(node) + static_cast<size_t>(i) * sizeof(Node));
        if ((entry->key.tt & 0x0F) == TypeNil)
            continue;
        if (!visitor(context, entry))
            return true;
    }
    return true;
}

struct FindContext
{
    const char* key;
    uint32_t length;
    TValue* out;
    bool found;
};

bool FindNodeVisitor(void* context, Node* node)
{
    FindContext* find = static_cast<FindContext*>(context);
    if ((node->key.tt & 0x0F) != TypeString || !node->key.value)
        return true;
    const void* string = reinterpret_cast<const void*>(static_cast<uintptr_t>(node->key.value));
    if (!ProbeRead(string, Off::StringData + 1))
        return true;
    if (Load<uint32_t>(string, Off::StringLen) != find->length)
        return true;
    const char* data = reinterpret_cast<const char*>(static_cast<const uint8_t*>(string) + Off::StringData);
    if (!ProbeRead(data, find->length + 1))
        return true;
    if (std::memcmp(data, find->key, find->length) != 0)
        return true;
    if (find->out)
        *find->out = node->value;
    find->found = true;
    return false;
}

bool NilNodeVisitor(void* context, Node* node)
{
    FindContext* find = static_cast<FindContext*>(context);
    if ((node->key.tt & 0x0F) != TypeString || !node->key.value)
        return true;
    const void* string = reinterpret_cast<const void*>(static_cast<uintptr_t>(node->key.value));
    if (!ProbeRead(string, Off::StringData + 1))
        return true;
    if (Load<uint32_t>(string, Off::StringLen) != find->length)
        return true;
    const char* data = reinterpret_cast<const char*>(static_cast<const uint8_t*>(string) + Off::StringData);
    if (!ProbeRead(data, find->length + 1))
        return true;
    if (std::memcmp(data, find->key, find->length) != 0)
        return true;
    node->value = MakeNil();
    find->found = true;
    return false;
}
} // namespace

LuaApi& Api()
{
    static LuaApi api = ResolveApi();
    return api;
}

bool ProbeRead(const void* address, size_t bytes)
{
    if (!address || bytes == 0)
        return false;
    __try
    {
        const volatile uint8_t* probe = static_cast<const volatile uint8_t*>(address);
        volatile uint8_t sink = 0;
        sink = static_cast<uint8_t>(sink ^ probe[0]);
        sink = static_cast<uint8_t>(sink ^ probe[bytes - 1]);
        (void)sink;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

bool ProbeWrite(void* address, size_t bytes)
{
    if (!address || bytes == 0)
        return false;
    __try
    {
        volatile uint8_t* probe = static_cast<volatile uint8_t*>(address);
        volatile uint8_t sink = 0;
        sink = static_cast<uint8_t>(sink ^ probe[0]);
        sink = static_cast<uint8_t>(sink ^ probe[bytes - 1]);
        (void)sink;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

void* GlobalState(void* L)
{
    if (!L)
        return nullptr;
    return reinterpret_cast<void*>(Load<uintptr_t>(L, Off::LGlobal));
}

void* GlobalsTable(void* L)
{
    if (!L)
        return nullptr;
    return reinterpret_cast<void*>(Load<uintptr_t>(L, Off::LGt));
}

void* RegistryTable(void* L)
{
    void* global = GlobalState(L);
    if (!global)
        return nullptr;

    const TValue registry = LoadTValue(static_cast<const uint8_t*>(global) + Off::GRegistry);
    if (registry.tt == TypeTable && registry.value)
        return reinterpret_cast<void*>(static_cast<uintptr_t>(registry.value));

    void* cached = reinterpret_cast<void*>(Load<uintptr_t>(global, Off::GRegistryCache));
    if (cached && ProbeRead(cached, 0x30))
        return cached;
    return nullptr;
}

uintptr_t StackTop(void* L)
{
    if (!L)
        return 0;
    return Load<uintptr_t>(L, Off::LTop);
}

void SetStackTop(void* L, uintptr_t top)
{
    if (!L)
        return;
    Store<uintptr_t>(L, Off::LTop, top);
}

int ArgCount(void* L)
{
    if (!L)
        return 0;
    const uintptr_t base = Load<uintptr_t>(L, Off::LBase);
    const uintptr_t top = Load<uintptr_t>(L, Off::LTop);
    if (!base || top < base)
        return 0;
    return static_cast<int>((top - base) / sizeof(TValue));
}

const TValue* ArgSlot(void* L, int index)
{
    if (!L || index < 1)
        return nullptr;
    const uintptr_t base = Load<uintptr_t>(L, Off::LBase);
    const uintptr_t top = Load<uintptr_t>(L, Off::LTop);
    if (!base || top < base)
        return nullptr;
    const uintptr_t slot = base + static_cast<uintptr_t>(index - 1) * sizeof(TValue);
    if (slot + sizeof(TValue) > top)
        return nullptr;
    return reinterpret_cast<const TValue*>(slot);
}

bool ArgString(void* L, int index, const char** data, uint32_t* length)
{
    if (data)
        *data = nullptr;
    if (length)
        *length = 0;
    const TValue* value = ArgSlot(L, index);
    if (!value || value->tt != TypeString || !value->value)
        return false;
    const void* string = reinterpret_cast<const void*>(static_cast<uintptr_t>(value->value));
    if (!ProbeRead(string, Off::StringData + 1))
        return false;
    const uint32_t len = Load<uint32_t>(string, Off::StringLen);
    if (len > (1u << 28))
        return false;
    const char* bytes = reinterpret_cast<const char*>(static_cast<const uint8_t*>(string) + Off::StringData);
    if (!ProbeRead(bytes, len + 1))
        return false;
    if (data)
        *data = bytes;
    if (length)
        *length = len;
    return true;
}

bool ArgNumber(void* L, int index, double* out)
{
    const TValue* value = ArgSlot(L, index);
    if (!value || value->tt != TypeNumber)
        return false;
    if (out)
        std::memcpy(out, &value->value, sizeof(double));
    return true;
}

bool ArgInteger(void* L, int index, int* out)
{
    const TValue* value = ArgSlot(L, index);
    if (!value)
        return false;
    if (value->tt == TypeNumber)
    {
        double number = 0.0;
        std::memcpy(&number, &value->value, sizeof(double));
        if (out)
            *out = static_cast<int>(number);
        return true;
    }
    if (value->tt == TypeString && value->value)
    {
        const void* string = reinterpret_cast<const void*>(static_cast<uintptr_t>(value->value));
        if (!ProbeRead(string, Off::StringData + 1))
            return false;
        const uint32_t len = Load<uint32_t>(string, Off::StringLen);
        if (len == 0 || len > 32)
            return false;
        const char* bytes = reinterpret_cast<const char*>(static_cast<const uint8_t*>(string) + Off::StringData);
        char buffer[33] = {};
        std::memcpy(buffer, bytes, len);
        char* end = nullptr;
        const long parsed = std::strtol(buffer, &end, 10);
        if (end == buffer)
            return false;
        if (out)
            *out = static_cast<int>(parsed);
        return true;
    }
    return false;
}

void* ArgClosure(void* L, int index)
{
    const TValue* value = ArgSlot(L, index);
    if (!value || value->tt != TypeFunction || !value->value)
        return nullptr;
    return reinterpret_cast<void*>(static_cast<uintptr_t>(value->value));
}

bool ArgTable(void* L, int index, TValue* out)
{
    const TValue* value = ArgSlot(L, index);
    if (!value || value->tt != TypeTable || !value->value)
        return false;
    if (out)
        *out = *value;
    return true;
}

bool EnsureStack(void* L, int slots)
{
    if (!L)
        return false;
    LuaApi& api = Api();
    if (!api.Ready)
        return false;
    if (slots <= 0)
        return true;

    const uintptr_t top = Load<uintptr_t>(L, Off::LTop);
    const uintptr_t ci = Load<uintptr_t>(L, Off::LCi);
    if (!top || !ci)
        return false;
    const uintptr_t limit = Load<uintptr_t>(reinterpret_cast<void*>(ci), Off::CiTop);
    if (top + static_cast<uintptr_t>(slots) * sizeof(TValue) <= limit)
        return true;
    if (!api.GrowStack(L, slots))
        return false;

    const uintptr_t newTop = Load<uintptr_t>(L, Off::LTop);
    const uintptr_t newCi = Load<uintptr_t>(L, Off::LCi);
    if (!newTop || !newCi)
        return false;
    const uintptr_t newLimit = Load<uintptr_t>(reinterpret_cast<void*>(newCi), Off::CiTop);
    return newTop + static_cast<uintptr_t>(slots) * sizeof(TValue) <= newLimit;
}

bool PushTValue(void* L, const TValue& value)
{
    if (!EnsureStack(L, 1))
        return false;
    const uintptr_t top = StackTop(L);
    if (!top)
        return false;
    StoreTValue(reinterpret_cast<void*>(top), value);
    SetStackTop(L, top + sizeof(TValue));
    return true;
}

void PopValues(void* L, int count)
{
    if (!L || count <= 0)
        return;
    const uintptr_t top = StackTop(L);
    const uintptr_t base = Load<uintptr_t>(L, Off::LBase);
    if (!top)
        return;
    uintptr_t target = top - static_cast<uintptr_t>(count) * sizeof(TValue);
    if (base && target < base)
        target = base;
    SetStackTop(L, target);
}

bool PushString(void* L, const char* text)
{
    if (!text || !EnsureStack(L, 1))
        return false;
    return PushVfStringVa(L, "%s", text) != nullptr;
}

bool PushNil(void* L)
{
    return PushTValue(L, MakeNil());
}

bool MakeTable(void* L, TValue* out)
{
    LuaApi& api = Api();
    if (!api.Ready || !L)
        return false;

    static volatile LONG counter = 0;
    char name[64] = {};
    const unsigned serial = static_cast<unsigned>(InterlockedIncrement(&counter));
    _snprintf_s(name, sizeof(name), _TRUNCATE, "__gcb_tbl_%u_%u",
        static_cast<unsigned>(GetCurrentProcessId()), serial);

    struct RegEntry
    {
        const char* name;
        void* function;
    };
    RegEntry empty[1] = { { nullptr, nullptr } };

    api.LuaLRegister(L, name, empty);

    const uintptr_t top = StackTop(L);
    if (!top)
        return false;
    const TValue table = LoadTValue(reinterpret_cast<const void*>(top - sizeof(TValue)));
    if (table.tt != TypeTable || !table.value)
        return false;
    if (out)
        *out = table;

    ReleaseFactoryKey(L, name);
    return true;
}

void ReleaseFactoryKey(void* L, const char* name)
{
    if (!L || !name)
        return;
    const uint32_t length = static_cast<uint32_t>(std::strlen(name));

    void* globals = GlobalsTable(L);
    if (globals)
        NilStringKey(globals, name, length);

    void* registry = RegistryTable(L);
    if (registry)
    {
        TValue loaded = MakeNil();
        if (FindStringKey(registry, "_LOADED", 7, &loaded) && loaded.tt == TypeTable && loaded.value)
            NilStringKey(reinterpret_cast<void*>(static_cast<uintptr_t>(loaded.value)), name, length);
    }
}

bool TableSet(void* L, const TValue* table, const TValue& key, const TValue& value)
{
    LuaApi& api = Api();
    if (!api.Ready || !L || !table)
        return false;
    TValue mutableKey = key;
    TValue mutableValue = value;
    api.VSetTable(L, table, &mutableKey, &mutableValue);
    return true;
}

bool TableSetIndex(void* L, const TValue* table, int index, const TValue& value)
{
    return TableSet(L, table, MakeNumber(static_cast<double>(index)), value);
}

bool TableSetString(void* L, const TValue* table, const char* key, const TValue& value)
{
    if (!L || !table || !key)
        return false;
    if (!PushString(L, key))
        return false;
    const uintptr_t top = StackTop(L);
    TValue* slot = reinterpret_cast<TValue*>(top - sizeof(TValue));
    TValue mutableValue = value;
    Api().VSetTable(L, table, slot, &mutableValue);
    PopValues(L, 1);
    return true;
}

bool FindStringKey(const void* table, const char* key, uint32_t length, TValue* out)
{
    FindContext context = { key, length, out, false };
    VisitNodes(const_cast<void*>(table), FindNodeVisitor, &context);
    return context.found;
}

bool NilStringKey(void* table, const char* key, uint32_t length)
{
    FindContext context = { key, length, nullptr, false };
    VisitNodes(table, NilNodeVisitor, &context);
    return context.found;
}

bool IsCollectableTag(uint32_t tag)
{
    return tag >= TypeString && tag <= TypeProto;
}

bool IsDefaultGcTag(uint32_t tag)
{
    return tag >= TypeTable && tag <= TypeObject;
}

bool ClosureIsC(const void* closure)
{
    return closure && Load<uint8_t>(closure, Off::ClosureIsC) != 0;
}

int ClosureUpvalueCount(const void* closure)
{
    return closure ? static_cast<int>(Load<uint8_t>(closure, Off::ClosureNupvalues)) : 0;
}

void* ClosureProto(const void* closure)
{
    if (!closure || ClosureIsC(closure))
        return nullptr;
    return reinterpret_cast<void*>(Load<uintptr_t>(closure, Off::ClosureProtoOrDebugName));
}

int ProtoUpvalueCount(const void* closure)
{
    void* proto = ClosureProto(closure);
    if (!proto)
        return 0;
    return static_cast<int>(Load<uint8_t>(proto, Off::ProtoNups));
}

bool GetClosureUpvalue(const void* closure, int index, TValue* out)
{
    if (!closure || !out || index < 1)
        return false;

    if (ClosureIsC(closure))
    {
        if (index > ClosureUpvalueCount(closure))
            return false;
        *out = LoadTValue(static_cast<const uint8_t*>(closure) + Off::ClosureCUpvals +
                          static_cast<size_t>(index - 1) * sizeof(TValue));
        return true;
    }

    if (index > ProtoUpvalueCount(closure))
        return false;

    const TValue reference = LoadTValue(static_cast<const uint8_t*>(closure) + Off::ClosureUpRefsOrCont +
                                        static_cast<size_t>(index - 1) * sizeof(TValue));
    if (reference.tt == TypeUpvalue && reference.value)
    {
        const void* upvalue = reinterpret_cast<const void*>(static_cast<uintptr_t>(reference.value));
        if (ProbeRead(upvalue, Off::UpValValuePtr + 8))
        {
            const uintptr_t valuePointer = Load<uintptr_t>(upvalue, Off::UpValValuePtr);
            if (valuePointer && ProbeRead(reinterpret_cast<const void*>(valuePointer), sizeof(TValue)))
            {
                *out = LoadTValue(reinterpret_cast<const void*>(valuePointer));
                return true;
            }
        }
    }

    *out = reference;
    return true;
}

bool SetClosureUpvalue(void* closure, int index, const TValue& value)
{
    if (!closure || index < 1)
        return false;

    if (ClosureIsC(closure))
    {
        if (index > ClosureUpvalueCount(closure))
            return false;
        void* slot = static_cast<uint8_t*>(closure) + Off::ClosureCUpvals +
                     static_cast<size_t>(index - 1) * sizeof(TValue);
        StoreTValue(slot, value);
        return true;
    }

    if (index > ProtoUpvalueCount(closure))
        return false;

    void* referenceSlot = static_cast<uint8_t*>(closure) + Off::ClosureUpRefsOrCont +
                          static_cast<size_t>(index - 1) * sizeof(TValue);
    const TValue reference = LoadTValue(referenceSlot);
    if (reference.tt == TypeUpvalue && reference.value)
    {
        void* upvalue = reinterpret_cast<void*>(static_cast<uintptr_t>(reference.value));
        if (ProbeRead(upvalue, Off::UpValValuePtr + 8))
        {
            void* valuePointer = reinterpret_cast<void*>(Load<uintptr_t>(upvalue, Off::UpValValuePtr));
            if (valuePointer && ProbeWrite(valuePointer, sizeof(TValue)))
            {
                StoreTValue(valuePointer, value);
                return true;
            }
        }
    }

    StoreTValue(referenceSlot, value);
    return true;
}

bool GetUpvalueName(const void* closure, int index, TValue* out)
{
    if (!closure || !out)
        return false;

    if (ClosureIsC(closure))
        return false;

    void* proto = ClosureProto(closure);
    if (!proto)
        return false;

    const int sizeUpvalues = static_cast<int>(Load<int32_t>(proto, Off::ProtoSizeUpvalues));
    if (index < 1 || index > sizeUpvalues)
        return false;

    const void* names = reinterpret_cast<const void*>(Load<uintptr_t>(proto, Off::ProtoUpvalueNames));
    if (!names)
        return false;

    const uintptr_t string = Load<uintptr_t>(names, static_cast<size_t>(index - 1) * sizeof(void*));
    if (!string)
        return false;

    *out = MakeObject(TypeString, reinterpret_cast<const void*>(string));
    return true;
}

int ProtoConstantCount(const void* closure)
{
    void* proto = ClosureProto(closure);
    if (!proto)
        return 0;
    const int32_t count = Load<int32_t>(proto, Off::ProtoSizeK);
    if (count < 0 || count > (1 << 22))
        return 0;
    return count;
}

bool GetProtoConstant(const void* closure, int index, TValue* out)
{
    void* proto = ClosureProto(closure);
    if (!proto || !out || index < 1 || index > ProtoConstantCount(closure))
        return false;
    const void* constants = reinterpret_cast<const void*>(Load<uintptr_t>(proto, Off::ProtoConstants));
    if (!constants)
        return false;
    const void* address = static_cast<const uint8_t*>(constants) + static_cast<size_t>(index - 1) * sizeof(TValue);
    if (!ProbeRead(address, sizeof(TValue)))
        return false;
    *out = LoadTValue(address);
    return true;
}

bool SetProtoConstant(void* closure, int index, const TValue& value)
{
    void* proto = ClosureProto(closure);
    if (!proto || index < 1 || index > ProtoConstantCount(closure))
        return false;
    void* constants = reinterpret_cast<void*>(Load<uintptr_t>(proto, Off::ProtoConstants));
    if (!constants)
        return false;
    void* address = static_cast<uint8_t*>(constants) + static_cast<size_t>(index - 1) * sizeof(TValue);
    if (!ProbeWrite(address, sizeof(TValue)))
        return false;
    StoreTValue(address, value);
    return true;
}

GcWalkStats WalkGcPages(void* L, GcObjectVisitor visitor, void* context)
{
    GcWalkStats stats = {};
    if (!L || !visitor)
        return stats;

    void* global = GlobalState(L);
    if (!global)
        return stats;

    const uint32_t lists[2] = { Off::GAllGcPages, Off::GAllGcPagesCage };
    const uint32_t maxPages = 200000;
    const uint32_t maxObjects = 4000000;

    for (int pass = 0; pass < 2; ++pass)
    {
        uint8_t* page = reinterpret_cast<uint8_t*>(Load<uintptr_t>(global, lists[pass]));
        uint32_t visited = 0;
        while (page && visited < maxPages)
        {
            if (!ProbeRead(page, Off::PageData))
            {
                stats.truncated = true;
                break;
            }

            const uint8_t* next = reinterpret_cast<const uint8_t*>(Load<uintptr_t>(page, Off::PageListNext));
            const int32_t pageSize = Load<int32_t>(page, Off::PageSize);
            const int32_t blockSize = Load<int32_t>(page, Off::PageBlockSize);

            if (pageSize >= static_cast<int32_t>(Off::PageData) && pageSize <= 0x400000 &&
                blockSize >= 8 && blockSize <= 0x400000)
            {
                const uint32_t blocks = static_cast<uint32_t>((pageSize - static_cast<int32_t>(Off::PageData)) / blockSize);
                uint8_t* data = page + Off::PageData;
                if (blocks <= 0x100000 && ProbeRead(data, static_cast<size_t>(blocks) * blockSize))
                {
                    for (uint32_t i = 0; i < blocks; ++i)
                    {
                        uint8_t* object = data + static_cast<size_t>(i) * blockSize;
                        const uint32_t tag = object[1];
                        if (tag == TypeNil)
                            continue;
                        ++stats.objects;
                        if (stats.objects > maxObjects)
                        {
                            stats.truncated = true;
                            return stats;
                        }
                        if (!visitor(context, object, tag))
                            return stats;
                    }
                }
            }

            page = const_cast<uint8_t*>(next);
            ++visited;
            ++stats.pages;
        }
    }

    return stats;
}

bool RegisterGlobals(void* L, const void* regs)
{
    LuaApi& api = Api();
    if (!api.Ready || !L || !regs)
        return false;
    void* globals = GlobalsTable(L);
    if (!globals)
        return false;
    if (!PushTValue(L, MakeObject(TypeTable, globals)))
        return false;
    api.LuaLRegister(L, nullptr, regs);
    PopValues(L, 1);
    return true;
}
} // namespace gcbridge
