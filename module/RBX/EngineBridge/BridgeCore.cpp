#include <RBX/EngineBridge/EngineBridge.hpp>

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace rbxbridge
{
    namespace
    {
        Runtime BuildRuntime()
        {
            Runtime runtime{};
            runtime.base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
            if (!runtime.base)
                return runtime;

            runtime.luaL_register = reinterpret_cast<decltype(runtime.luaL_register)>(runtime.base + RvaLuaLRegister);
            runtime.luaL_findtable = reinterpret_cast<decltype(runtime.luaL_findtable)>(runtime.base + RvaLuaLFindTable);
            runtime.pushvfstring = reinterpret_cast<decltype(runtime.pushvfstring)>(runtime.base + RvaLuaPushVfString);
            runtime.pushinteger = reinterpret_cast<decltype(runtime.pushinteger)>(runtime.base + RvaLuaPushInteger);
            runtime.pushlightuserdata = reinterpret_cast<decltype(runtime.pushlightuserdata)>(runtime.base + RvaLuaPushLightUserdata);
            runtime.gettable = reinterpret_cast<decltype(runtime.gettable)>(runtime.base + RvaLuaVGetTable);
            runtime.settable = reinterpret_cast<decltype(runtime.settable)>(runtime.base + RvaLuaVSetTable);
            runtime.pcall = reinterpret_cast<decltype(runtime.pcall)>(runtime.base + RvaLuaPCall);
            runtime.growstack = reinterpret_cast<decltype(runtime.growstack)>(runtime.base + RvaLuaDGrowStack);
            runtime.ready = true;
            return runtime;
        }

        constexpr std::size_t kMaxClassText = 96;

        const char* PushFormatted(lua_State* L, const char* format, ...)
        {
            va_list args;
            va_start(args, format);
            const char* result = GetRuntime().pushvfstring(L, format, args);
            va_end(args);
            return result;
        }
    }

    Runtime& GetRuntime()
    {
        static Runtime runtime = BuildRuntime();
        return runtime;
    }

    bool ReadMemory(const void* address, void* out, std::size_t size)
    {
        if (!address || !out || !size)
            return false;

        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info))
            return false;
        if (info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0)
            return false;

        const std::uintptr_t start = reinterpret_cast<std::uintptr_t>(address);
        const std::uintptr_t regionEnd = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
        if (start + size < start || start + size > regionEnd)
            return false;

        __try
        {
            std::memcpy(out, address, size);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    std::uintptr_t ReadPointer(std::uintptr_t address)
    {
        std::uintptr_t value = 0;
        if (!ReadMemory(reinterpret_cast<const void*>(address), &value, sizeof(value)))
            return 0;
        return value;
    }

    std::uint32_t ReadU32(std::uintptr_t address)
    {
        std::uint32_t value = 0;
        if (!ReadMemory(reinterpret_cast<const void*>(address), &value, sizeof(value)))
            return 0;
        return value;
    }

    std::uint8_t ReadU8(std::uintptr_t address)
    {
        std::uint8_t value = 0;
        if (!ReadMemory(reinterpret_cast<const void*>(address), &value, sizeof(value)))
            return 0;
        return value;
    }

    bool IsThreadPointer(std::uintptr_t address)
    {
        if (!address)
            return false;
        std::uint8_t tag = 0;
        if (!ReadMemory(reinterpret_cast<const void*>(address + LStateThreadTag), &tag, sizeof(tag)))
            return false;
        return tag == LuaTThread;
    }

    bool EnsureStack(lua_State* L, int slots)
    {
        if (!L || slots <= 0)
            return true;
        Runtime& runtime = GetRuntime();
        if (!runtime.ready)
            return false;
        return runtime.growstack(L, slots) != 0;
    }

    std::ptrdiff_t TopOffset(lua_State* L)
    {
        TValue* stack = *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateStack);
        return reinterpret_cast<char*>(StackTop(L)) - reinterpret_cast<char*>(stack);
    }

    void SetTopToOffset(lua_State* L, std::ptrdiff_t offset)
    {
        TValue* stack = *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateStack);
        *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateTop) =
            reinterpret_cast<TValue*>(reinterpret_cast<char*>(stack) + offset);
    }

    TValue* Argument(lua_State* L, int index)
    {
        if (!L || index < 1)
            return nullptr;
        return StackBase(L) + (index - 1);
    }

    int ArgumentCount(lua_State* L)
    {
        if (!L)
            return 0;
        const std::ptrdiff_t count = reinterpret_cast<char*>(StackTop(L)) - reinterpret_cast<char*>(StackBase(L));
        return static_cast<int>(count / static_cast<std::ptrdiff_t>(sizeof(TValue)));
    }

    bool ArgumentString(lua_State* L, int index, const char** out, std::size_t* length)
    {
        TValue* value = Argument(L, index);
        if (!value || value->tt != LuaTString || !value->value)
            return false;

        std::uint32_t size = 0;
        if (!ReadMemory(reinterpret_cast<const void*>(value->value + 0x14), &size, sizeof(size)))
            return false;
        const char* text = reinterpret_cast<const char*>(value->value + 0x18);
        if (!text)
            return false;
        if (out)
            *out = text;
        if (length)
            *length = size;
        return true;
    }

    bool ArgumentStringCopy(lua_State* L, int index, char* out, std::size_t capacity)
    {
        if (!out || capacity == 0)
            return false;
        out[0] = '\0';

        const char* text = nullptr;
        std::size_t length = 0;
        if (!ArgumentString(L, index, &text, &length) || !text)
            return false;

        const std::size_t copied = length < capacity - 1 ? length : capacity - 1;
        if (copied > 0)
            std::memcpy(out, text, copied);
        out[copied] = '\0';
        return true;
    }

    double ArgumentNumber(lua_State* L, int index, double fallback)
    {
        TValue* value = Argument(L, index);
        if (!value)
            return fallback;
        if (value->tt == LuaTNumber)
        {
            double number = 0.0;
            std::memcpy(&number, &value->value, sizeof(number));
            return number;
        }
        return fallback;
    }

    bool ArgumentBoolean(lua_State* L, int index)
    {
        TValue* value = Argument(L, index);
        if (!value)
            return false;
        if (value->tt == LuaTBoolean)
            return value->value != 0;
        if (value->tt == LuaTNumber)
            return ArgumentNumber(L, index, 0.0) != 0.0;
        return false;
    }

    bool PushValue(lua_State* L, const TValue& value)
    {
        const TValue copy = value;
        if (!EnsureStack(L, 1))
            return false;
        TValue* slot = StackTop(L);
        *slot = copy;
        *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateTop) = slot + 1;
        return true;
    }

    bool PushString(lua_State* L, const char* text)
    {
        if (!L || !text)
            return false;
        if (!EnsureStack(L, 1))
            return false;
        Runtime& runtime = GetRuntime();
        if (!runtime.ready)
            return false;
        PushFormatted(L, "%s", text);
        return true;
    }

    bool PushInteger(lua_State* L, int value)
    {
        if (!EnsureStack(L, 1))
            return false;
        GetRuntime().pushinteger(L, value);
        return true;
    }

    bool PushBoolean(lua_State* L, bool value)
    {
        TValue item{};
        item.value = value ? 1u : 0u;
        item.tt = LuaTBoolean;
        return PushValue(L, item);
    }

    bool PushLightUserdata(lua_State* L, void* value)
    {
        if (!EnsureStack(L, 1))
            return false;
        GetRuntime().pushlightuserdata(L, value);
        return true;
    }

    bool GetGlobal(lua_State* L, const char* name, TValue* out)
    {
        if (!L || !name || !out)
            return false;
        void* gt = *reinterpret_cast<void**>(reinterpret_cast<char*>(L) + 0x50);
        if (!gt)
            return false;
        TValue table{ reinterpret_cast<std::uint64_t>(gt), 0, LuaTTable };
        return GetField(L, &table, name, out);
    }

    bool GetInternal(lua_State* L, const char* name, TValue* out)
    {
        TValue internal;
        if (!GetGlobal(L, "__rbxbridge_internal", &internal) || internal.tt != LuaTTable)
            return false;
        return GetField(L, &internal, name, out);
    }

    bool GetField(lua_State* L, const TValue* table, const char* key, TValue* out)
    {
        if (!L || !table || !key || !out)
            return false;

        const TValue object = *table;
        if (!EnsureStack(L, 2))
            return false;

        const std::ptrdiff_t save = TopOffset(L);
        if (!PushString(L, key))
        {
            SetTopToOffset(L, save);
            return false;
        }

        TValue* keySlot = reinterpret_cast<TValue*>(reinterpret_cast<char*>(*reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateStack)) + save);
        TValue* resultSlot = StackTop(L);
        bool ok = false;
        try
        {
            GetRuntime().gettable(L, &object, keySlot, resultSlot);
            ok = true;
        }
        catch (...)
        {
            ok = false;
        }
        if (!ok)
        {
            SetTopToOffset(L, save);
            return false;
        }

        *out = *resultSlot;
        SetTopToOffset(L, save);
        return out->tt != LuaTNil;
    }

    bool GetIndex(lua_State* L, const TValue* table, int index, TValue* out)
    {
        if (!L || !table || table->tt != LuaTTable || !out)
            return false;

        const TValue object = *table;
        if (!EnsureStack(L, 2))
            return false;

        const std::ptrdiff_t save = TopOffset(L);
        if (!PushInteger(L, index))
        {
            SetTopToOffset(L, save);
            return false;
        }

        TValue* keySlot = reinterpret_cast<TValue*>(reinterpret_cast<char*>(*reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateStack)) + save);
        TValue* resultSlot = StackTop(L);
        bool ok = false;
        try
        {
            GetRuntime().gettable(L, &object, keySlot, resultSlot);
            ok = true;
        }
        catch (...)
        {
            ok = false;
        }
        if (!ok)
        {
            SetTopToOffset(L, save);
            return false;
        }

        *out = *resultSlot;
        SetTopToOffset(L, save);
        return out->tt != LuaTNil;
    }

    namespace
    {
        bool PutValue(lua_State* L, std::uint64_t tableValue, const TValue* key, const TValue* value)
        {
            if (!key || !value)
                return false;

            const TValue keyCopy = *key;
            const TValue valueCopy = *value;
            if (!EnsureStack(L, 2))
                return false;

            const std::ptrdiff_t save = TopOffset(L);
            TValue* keySlot = StackTop(L);
            *keySlot = keyCopy;
            TValue* valueSlot = keySlot + 1;
            *valueSlot = valueCopy;
            *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateTop) = valueSlot + 1;

            TValue table{ tableValue, 0, LuaTTable };
            bool ok = false;
            try
            {
                GetRuntime().settable(L, &table, keySlot, valueSlot);
                ok = true;
            }
            catch (...)
            {
                ok = false;
            }
            SetTopToOffset(L, save);
            return ok;
        }
    }

    bool SetField(lua_State* L, std::uint64_t table, const char* key, const TValue* value)
    {
        if (!L || !key || !value)
            return false;

        const TValue valueCopy = *value;
        if (!EnsureStack(L, 1))
            return false;

        const std::ptrdiff_t save = TopOffset(L);
        if (!PushString(L, key))
        {
            SetTopToOffset(L, save);
            return false;
        }
        TValue* keySlot = reinterpret_cast<TValue*>(reinterpret_cast<char*>(*reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateStack)) + save);
        const bool ok = PutValue(L, table, keySlot, &valueCopy);
        SetTopToOffset(L, save);
        return ok;
    }

    bool SetIndex(lua_State* L, std::uint64_t table, int index, const TValue* value)
    {
        if (!L || !value)
            return false;

        const TValue valueCopy = *value;
        if (!EnsureStack(L, 1))
            return false;

        const std::ptrdiff_t save = TopOffset(L);
        if (!PushInteger(L, index))
        {
            SetTopToOffset(L, save);
            return false;
        }
        TValue* keySlot = reinterpret_cast<TValue*>(reinterpret_cast<char*>(*reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateStack)) + save);
        const bool ok = PutValue(L, table, keySlot, &valueCopy);
        SetTopToOffset(L, save);
        return ok;
    }

    namespace
    {
        void DeleteGlobal(lua_State* L, const char* name)
        {
            void* gt = *reinterpret_cast<void**>(reinterpret_cast<char*>(L) + 0x50);
            if (!gt)
                return;

            const std::ptrdiff_t save = TopOffset(L);
            if (!PushString(L, name))
            {
                SetTopToOffset(L, save);
                return;
            }
            TValue* keySlot = reinterpret_cast<TValue*>(reinterpret_cast<char*>(*reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateStack)) + save);
            TValue nil{};
            TValue* valueSlot = StackTop(L);
            *valueSlot = nil;
            *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateTop) = valueSlot + 1;

            TValue table{ reinterpret_cast<std::uint64_t>(gt), 0, LuaTTable };
            try
            {
                GetRuntime().settable(L, &table, keySlot, valueSlot);
            }
            catch (...)
            {
            }
            SetTopToOffset(L, save);
        }
    }

    bool NewTable(lua_State* L, TValue* out)
    {
        if (!L || !out)
            return false;
        if (!EnsureStack(L, 2))
            return false;

        const std::ptrdiff_t save = TopOffset(L);
        DeleteGlobal(L, "__rbxbridge_tmp");
        const char* error = GetRuntime().luaL_findtable(L, LuaGlobalsIndex, "__rbxbridge_tmp", 0);
        if (error)
        {
            SetTopToOffset(L, save);
            return false;
        }

        TValue* created = StackTop(L) - 1;
        if (!created || created->tt != LuaTTable || !created->value)
        {
            SetTopToOffset(L, save);
            return false;
        }

        *out = *created;
        DeleteGlobal(L, "__rbxbridge_tmp");
        return true;
    }

    bool Call(lua_State* L, TValue* funcSlot, int nargs, int nresults)
    {
        (void)funcSlot;
        if (!L)
            return false;
        return GetRuntime().pcall(L, nargs, nresults, 0) == 0;
    }

    bool GetLocalPlayer(lua_State* L, TValue* out)
    {
        if (!L || !out)
            return false;

        TValue game;
        if (!GetGlobal(L, "game", &game) || game.tt != LuaTUserdata)
            return false;

        TValue getService;
        if (!GetField(L, &game, "GetService", &getService) || getService.tt != LuaTFunction)
            return false;

        const std::ptrdiff_t save = TopOffset(L);
        if (!EnsureStack(L, 4))
        {
            SetTopToOffset(L, save);
            return false;
        }

        TValue* slot = StackTop(L);
        *slot = getService;
        TValue* first = slot + 1;
        *first = game;
        *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateTop) = first + 1;

        if (!PushString(L, "Players"))
        {
            SetTopToOffset(L, save);
            return false;
        }

        if (!Call(L, slot, 2, 1))
        {
            SetTopToOffset(L, save);
            return false;
        }

        TValue players = *(StackTop(L) - 1);
        if (players.tt != LuaTUserdata)
        {
            SetTopToOffset(L, save);
            return false;
        }

        const bool found = GetField(L, &players, "LocalPlayer", out) && out->tt == LuaTUserdata;
        SetTopToOffset(L, save);
        return found;
    }

    std::uintptr_t InstanceFromUserdata(const TValue* value)
    {
        if (!value || value->tt != LuaTUserdata || !value->value)
            return 0;

        const std::uintptr_t payload = static_cast<std::uintptr_t>(value->value) + 16;
        const std::uintptr_t instance = ReadPointer(payload);
        if (!instance)
            return 0;
        if (!ReadPointer(instance + 0x18))
            return 0;
        return instance;
    }

    bool InstanceIsClass(std::uintptr_t instance, const char* className)
    {
        if (!instance || !className)
            return false;

        const std::uintptr_t descriptor = ReadPointer(instance + 0x18);
        if (!descriptor)
            return false;
        const std::uintptr_t text = ReadPointer(descriptor + 0x08);
        if (!text)
            return false;

        char buffer[kMaxClassText]{};
        if (!ReadMemory(reinterpret_cast<const void*>(text), buffer, sizeof(buffer) - 1))
            return false;
        buffer[sizeof(buffer) - 1] = '\0';
        return std::strcmp(buffer, className) == 0;
    }

    int __cdecl Noop(lua_State* L)
    {
        (void)L;
        return 0;
    }

    const LuaReg kCoreRegs[] =
    {
        { "__noop", Noop },
        { nullptr, nullptr }
    };
}