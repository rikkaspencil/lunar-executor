#include "GCBridge.hpp"
#include "GCBridgeRuntime.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstring>

// The GCObject count ceiling keeps a corrupted page walk from filling the heap.
namespace
{
constexpr uint32_t kResultLimit = 200000;

struct CollectContext
{
    void* L;
    gcbridge::TValue table;
    int index;
    uint32_t tag;        // 0 means "default GC set"
    bool includeStrings;
    uint32_t visits;
};

bool CollectVisitor(void* context, void* object, uint32_t tag)
{
    CollectContext* collect = static_cast<CollectContext*>(context);
    const bool wanted = collect->tag
        ? (tag == collect->tag)
        : (gcbridge::IsDefaultGcTag(tag) || (collect->includeStrings && tag == gcbridge::TypeString));
    if (!wanted)
        return true;

    ++collect->index;
    const gcbridge::TValue key = gcbridge::MakeNumber(static_cast<double>(collect->index));
    const gcbridge::TValue value = gcbridge::MakeObject(tag, object);
    gcbridge::TableSet(collect->L, &collect->table, key, value);
    return static_cast<uint32_t>(collect->index) < kResultLimit;
}

bool EqualsIgnoreCase(const char* left, const char* right, size_t length)
{
    for (size_t i = 0; i < length; ++i)
    {
        char a = left[i];
        char b = right[i];
        if (a >= 'A' && a <= 'Z')
            a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z')
            b = static_cast<char>(b - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}

bool ParseTypeName(const char* name, uint32_t length, uint32_t* tag)
{
    struct Entry
    {
        const char* name;
        uint32_t tag;
    };
    static const Entry kTypes[] = {
        { "table", gcbridge::TypeTable },
        { "function", gcbridge::TypeFunction },
        { "thread", gcbridge::TypeThread },
        { "userdata", gcbridge::TypeUserdata },
        { "string", gcbridge::TypeString },
        { "proto", gcbridge::TypeProto },
        { "buffer", gcbridge::TypeBuffer },
        { "class", gcbridge::TypeClass },
        { "object", gcbridge::TypeObject },
        { "upvalue", gcbridge::TypeUpvalue },
    };

    for (const Entry& entry : kTypes)
    {
        const size_t entryLength = std::strlen(entry.name);
        if (entryLength != length)
            continue;
        if (EqualsIgnoreCase(entry.name, name, length))
        {
            if (tag)
                *tag = entry.tag;
            return true;
        }
    }
    return false;
}

int ImplGetGC(void* L)
{
    bool includeStrings = false;
    const gcbridge::TValue* first = gcbridge::ArgSlot(L, 1);
    if (first && gcbridge::IsTruthy(*first))
        includeStrings = true;

    gcbridge::TValue table;
    if (!gcbridge::MakeTable(L, &table))
        return 0;

    CollectContext collect = { L, table, 0, 0, includeStrings, 0 };
    gcbridge::WalkGcPages(L, CollectVisitor, &collect);
    return 1;
}

int ImplGetReg(void* L)
{
    void* registry = gcbridge::RegistryTable(L);
    if (!registry)
    {
        gcbridge::PushNil(L);
        return 1;
    }
    gcbridge::PushTValue(L, gcbridge::MakeObject(gcbridge::TypeTable, registry));
    return 1;
}

int ImplGetUpvalues(void* L)
{
    void* closure = gcbridge::ArgClosure(L, 1);
    if (!closure)
        return 0;

    int count = gcbridge::ClosureIsC(closure) ? gcbridge::ClosureUpvalueCount(closure)
                                              : gcbridge::ProtoUpvalueCount(closure);
    if (count < 0)
        count = 0;
    if (count > 255)
        count = 255;

    gcbridge::TValue table;
    if (!gcbridge::MakeTable(L, &table))
        return 0;

    for (int index = 1; index <= count; ++index)
    {
        gcbridge::TValue value = gcbridge::MakeNil();
        if (!gcbridge::GetClosureUpvalue(closure, index, &value))
            break;
        gcbridge::TableSetIndex(L, &table, index, value);
    }
    return 1;
}

int ImplGetUpvalue(void* L)
{
    void* closure = gcbridge::ArgClosure(L, 1);
    int index = 0;
    if (!closure || !gcbridge::ArgInteger(L, 2, &index) || index < 1)
    {
        gcbridge::PushNil(L);
        return 1;
    }

    gcbridge::TValue value = gcbridge::MakeNil();
    if (!gcbridge::GetClosureUpvalue(closure, index, &value))
        value = gcbridge::MakeNil();
    gcbridge::PushTValue(L, value);
    return 1;
}

int ImplSetUpvalue(void* L)
{
    void* closure = gcbridge::ArgClosure(L, 1);
    int index = 0;
    const gcbridge::TValue* value = gcbridge::ArgSlot(L, 3);
    if (!closure || !value || !gcbridge::ArgInteger(L, 2, &index) || index < 1)
    {
        gcbridge::PushNil(L);
        return 1;
    }

    if (!gcbridge::SetClosureUpvalue(closure, index, *value))
    {
        gcbridge::PushNil(L);
        return 1;
    }

    gcbridge::TValue name = gcbridge::MakeNil();
    if (gcbridge::GetUpvalueName(closure, index, &name))
        gcbridge::PushTValue(L, name);
    else
        gcbridge::PushString(L, "");
    return 1;
}

int ImplGetConstants(void* L)
{
    void* closure = gcbridge::ArgClosure(L, 1);
    if (!closure)
        return 0;

    int count = gcbridge::ProtoConstantCount(closure);
    if (count > 65535)
        count = 65535;

    gcbridge::TValue table;
    if (!gcbridge::MakeTable(L, &table))
        return 0;

    for (int index = 1; index <= count; ++index)
    {
        gcbridge::TValue value = gcbridge::MakeNil();
        if (!gcbridge::GetProtoConstant(closure, index, &value))
            break;
        gcbridge::TableSetIndex(L, &table, index, value);
    }
    return 1;
}

int ImplGetConstant(void* L)
{
    void* closure = gcbridge::ArgClosure(L, 1);
    int index = 0;
    if (!closure || !gcbridge::ArgInteger(L, 2, &index) || index < 1)
    {
        gcbridge::PushNil(L);
        return 1;
    }

    gcbridge::TValue value = gcbridge::MakeNil();
    if (!gcbridge::GetProtoConstant(closure, index, &value))
        value = gcbridge::MakeNil();
    gcbridge::PushTValue(L, value);
    return 1;
}

int ImplSetConstant(void* L)
{
    void* closure = gcbridge::ArgClosure(L, 1);
    int index = 0;
    const gcbridge::TValue* value = gcbridge::ArgSlot(L, 3);
    if (!closure || !value || !gcbridge::ArgInteger(L, 2, &index) || index < 1)
    {
        gcbridge::PushNil(L);
        return 1;
    }

    const bool written = gcbridge::SetProtoConstant(closure, index, *value);
    gcbridge::PushTValue(L, gcbridge::MakeBoolean(written));
    return 1;
}

int ImplFilterGC(void* L)
{
    const char* name = nullptr;
    uint32_t length = 0;
    if (!gcbridge::ArgString(L, 1, &name, &length))
    {
        gcbridge::PushNil(L);
        return 1;
    }

    uint32_t tag = 0;
    if (!ParseTypeName(name, length, &tag))
    {
        gcbridge::PushNil(L);
        return 1;
    }

    gcbridge::TValue table;
    if (!gcbridge::MakeTable(L, &table))
        return 0;

    CollectContext collect = { L, table, 0, tag, false, 0 };
    gcbridge::WalkGcPages(L, CollectVisitor, &collect);
    return 1;
}

struct RegEntry
{
    const char* name;
    void* function;
};

const RegEntry kGcRegs[] = {
    { "getgc", reinterpret_cast<void*>(&ImplGetGC) },
    { "getreg", reinterpret_cast<void*>(&ImplGetReg) },
    { "getupvalues", reinterpret_cast<void*>(&ImplGetUpvalues) },
    { "getupvalue", reinterpret_cast<void*>(&ImplGetUpvalue) },
    { "setupvalue", reinterpret_cast<void*>(&ImplSetUpvalue) },
    { "getconstants", reinterpret_cast<void*>(&ImplGetConstants) },
    { "getconstant", reinterpret_cast<void*>(&ImplGetConstant) },
    { "setconstant", reinterpret_cast<void*>(&ImplSetConstant) },
    { "filtergc", reinterpret_cast<void*>(&ImplFilterGC) },
    { nullptr, nullptr },
};
} // namespace

extern "C" void RegisterGCBridge(struct lua_State* L)
{
    if (!L)
        return;

    __try
    {
        gcbridge::RegisterGlobals(reinterpret_cast<void*>(L), kGcRegs);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return;
    }
}
