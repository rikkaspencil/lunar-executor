#include <RBX/EngineBridge/ClosureBridge.hpp>

#include <cstring>

namespace closurebridge
{
    std::uint8_t MetamethodCacheBit(const char* name)
    {
        if (!name)
            return 0;
        static const char* const kNames[] =
        {
            "__index", "__newindex", "__mode", "__namecall",
            "__call", "__iter", "__len", "__eq"
        };
        for (std::uint32_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i)
        {
            if (std::strcmp(name, kNames[i]) == 0)
                return static_cast<std::uint8_t>(1u << i);
        }
        return 0;
    }

    namespace
    {
        const char* TagName(std::uint32_t tag)
        {
            switch (tag)
            {
            case TagNil: return "nil";
            case TagBoolean: return "boolean";
            case TagNumber: return "number";
            case TagString: return "string";
            case TagTable: return "table";
            case TagFunction: return "function";
            case TagUserdata: return "userdata";
            case TagLightUserdata: return "lightuserdata";
            default: return "value";
            }
        }

        bool RequireTable(lua_State* L, const char* function, const TValue* value, void** table)
        {
            if (!value || value->tt != TagTable || !value->value)
                Raise(L, "%s: table expected, got %s", function, value ? TagName(value->tt) : "nothing");
            *table = reinterpret_cast<void*>(value->value);
            return true;
        }

        bool PushStringValue(lua_State* L, std::uint64_t string)
        {
            TValue value{};
            value.value = string;
            value.tt = TagString;
            return rbxbridge::PushValue(L, value);
        }
    }

    int __cdecl SetReadonly(lua_State* L)
    {
        void* table = nullptr;
        RequireTable(L, "setreadonly", Argument(L, 1), &table);
        if (ArgumentCount(L) < 2)
            Raise(L, "setreadonly: boolean expected as the second argument");

        const bool readonly = rbxbridge::ArgumentBoolean(L, 2);

        if (!WriteByte(table, Off::TableReadonly, readonly ? 1 : 0))
            Raise(L, "setreadonly: the readonly byte at table+0x05 is not writable");

        return 0;
    }

    int __cdecl IsReadonly(lua_State* L)
    {
        void* table = nullptr;
        RequireTable(L, "isreadonly", Argument(L, 1), &table);

        std::uint8_t readonly = 0;
        if (!ReadByte(table, Off::TableReadonly, &readonly))
            Raise(L, "isreadonly: the readonly byte at table+0x05 is not readable");

        rbxbridge::PushBoolean(L, readonly != 0);
        return 1;
    }

    int __cdecl MakeReadonly(lua_State* L)
    {
        void* table = nullptr;
        RequireTable(L, "make_readonly", Argument(L, 1), &table);
        if (!WriteByte(table, Off::TableReadonly, 1))
            Raise(L, "make_readonly: the readonly byte at table+0x05 is not writable");
        return 0;
    }

    int __cdecl MakeWriteable(lua_State* L)
    {
        void* table = nullptr;
        RequireTable(L, "make_writeable", Argument(L, 1), &table);
        if (!WriteByte(table, Off::TableReadonly, 0))
            Raise(L, "make_writeable: the readonly byte at table+0x05 is not writable");
        return 0;
    }

    int __cdecl GetNamecallMethod(lua_State* L)
    {
        void* namecall = nullptr;
        if (!ReadField(L, Off::LNameCall, &namecall, sizeof(namecall)) || !namecall)
        {
            TValue nil{};
            nil.tt = TagNil;
            rbxbridge::PushValue(L, nil);
            return 1;
        }

        std::uint8_t tag = 0;
        std::uint32_t length = 0;
        if (!ReadField(namecall, 1, &tag, sizeof(tag)) || tag != TagString ||
            !ReadField(namecall, Off::StringLen, &length, sizeof(length)) || length > 0x10000)
        {
            Raise(L, "getnamecallmethod: L+0x28 does not hold a string, the namecall field moved");
        }

        PushStringValue(L, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(namecall)));
        return 1;
    }

    int __cdecl SetNamecallMethod(lua_State* L)
    {
        const TValue* name = Argument(L, 1);
        if (!name || name->tt != TagString || !name->value)
            Raise(L, "setnamecallmethod: string expected");

        // Every engine string is interned, so the argument's TString can be published as the
        // namecall name directly. No string table walk and no allocation is needed.
        const TValue interned = *name;

        // Root the string before publishing it, so the collector can never see L->namecall
        // pointing at a freed string even if the current frame is unwound early.
        if (!AnchorValue(L, "__namecall", interned))
            Raise(L, "setnamecallmethod: the name could not be rooted in the bridge registry");

        if (!WriteField(L, Off::LNameCall, &interned.value, sizeof(void*)))
            Raise(L, "setnamecallmethod: L+0x28 is not writable, the namecall field moved");

        return 0;
    }

    const LuaReg kMetatableRegs[] =
    {
        { "setreadonly", SetReadonly },
        { "isreadonly", IsReadonly },
        { "make_readonly", MakeReadonly },
        { "makereadonly", MakeReadonly },
        { "make_writeable", MakeWriteable },
        { "makewriteable", MakeWriteable },
        { "getnamecallmethod", GetNamecallMethod },
        { "setnamecallmethod", SetNamecallMethod },
        { nullptr, nullptr }
    };
}
