#include "BridgeSupport.hpp"

#include <cstring>

namespace bridge
{
    namespace
    {
        TValue MakeNil()
        {
            TValue value{};
            value.tt = rbxbridge::LuaTNil;
            return value;
        }

        TValue MakeNumber(double Number)
        {
            TValue value{};
            value.tt = rbxbridge::LuaTNumber;
            std::memcpy(&value.value, &Number, sizeof(Number));
            return value;
        }
    }

    std::ptrdiff_t SavedTop(lua_State* L)
    {
        return rbxbridge::TopOffset(L);
    }

    void RestoreTop(lua_State* L, std::ptrdiff_t Offset)
    {
        rbxbridge::SetTopToOffset(L, Offset);
    }

    TValue* SlotAt(lua_State* L, std::ptrdiff_t Offset)
    {
        auto stack = *reinterpret_cast<char**>(reinterpret_cast<char*>(L) + rbxbridge::LStateStack);
        if (!stack)
            return nullptr;
        return reinterpret_cast<TValue*>(stack + Offset);
    }

    std::uint64_t GlobalsTable(lua_State* L)
    {
        auto globals = *reinterpret_cast<void**>(reinterpret_cast<char*>(L) + rbxbridge::LStateGlobal);
        return reinterpret_cast<std::uint64_t>(globals);
    }

    bool PushNil(lua_State* L)
    {
        return rbxbridge::PushValue(L, MakeNil());
    }

    bool PushNumber(lua_State* L, double Value)
    {
        return rbxbridge::PushValue(L, MakeNumber(Value));
    }

    bool PushBool(lua_State* L, bool Value)
    {
        return rbxbridge::PushBoolean(L, Value);
    }

    bool PushInteger(lua_State* L, int Value)
    {
        return rbxbridge::PushInteger(L, Value);
    }

    bool PushString(lua_State* L, const char* Text)
    {
        return rbxbridge::PushString(L, Text ? Text : "");
    }

    bool PushString(lua_State* L, const std::string& Text)
    {
        return rbxbridge::PushString(L, Text.c_str());
    }

    bool PushValueCopy(lua_State* L, const TValue& Value)
    {
        return rbxbridge::PushValue(L, Value);
    }

    bool MakeTable(lua_State* L, TValue& Out)
    {
        Out = MakeNil();
        static volatile long Counter = 0;
        char Name[64] = {};
        std::snprintf(Name, sizeof(Name), "__lunar_tbl_%u_%ld", static_cast<unsigned>(GetCurrentProcessId()),
                      static_cast<long>(InterlockedIncrement(&Counter)));
        struct EmptyReg { const char* Name; void* Function; };
        static EmptyReg kEmpty[1] = { { nullptr, nullptr } };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const void*);
        auto* Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        reinterpret_cast<RegFn>(Base + 0x255FF60)(L, Name, static_cast<const void*>(kEmpty));
        if (!GetGlobalValue(L, Name, Out) || !IsTable(Out))
            return false;
        if (Out.value)
            *reinterpret_cast<unsigned char*>(Out.value + 0x05) = 0;
        // Clear the serial name from the globals table so table creation does not pollute
        // the environment that attribution tests enumerate.
        {
            const std::uint64_t globals = GlobalsTable(L);
            TValue Nil = MakeNil();
            if (globals)
                rbxbridge::SetField(L, globals, Name, &Nil);
        }
        return true;
    }

    static TValue g_BridgeContainer{};
    static bool g_BridgeContainerValid = false;

    static bool EnsureContainer(lua_State* L)
    {
        if (g_BridgeContainerValid)
            return true;
        struct EmptyReg { const char* Name; void* Function; };
        static EmptyReg kEmpty[1] = { { nullptr, nullptr } };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const void*);
        auto* Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        reinterpret_cast<RegFn>(Base + 0x255FF60)(L, "__lunar_bridge_surface", static_cast<const void*>(kEmpty));
        TValue Captured = MakeNil();
        if (!GetGlobalValue(L, "__lunar_bridge_surface", Captured) || !IsTable(Captured))
            return false;
        g_BridgeContainer = Captured;
        g_BridgeContainerValid = true;
        return true;
    }

    bool GetGlobalValue(lua_State* L, const char* Name, TValue& Out)
    {
        Out = MakeNil();
        if (rbxbridge::GetGlobal(L, Name, &Out) && Out.tt != 0)
            return true;
        if (g_BridgeContainerValid && IsTable(g_BridgeContainer))
            return GetField(L, &g_BridgeContainer, Name, &Out) && Out.tt != 0;
        return false;
    }

    bool SetGlobalValue(lua_State* L, const char* Name, const TValue& Value)
    {
        const std::uint64_t globals = GlobalsTable(L);
        if (globals && rbxbridge::SetField(L, globals, Name, &Value))
            return true;
        if (EnsureContainer(L))
            return rbxbridge::SetField(L, static_cast<std::uint64_t>(g_BridgeContainer.value), Name, &Value);
        return false;
    }

    bool GetFieldAny(lua_State* L, const TValue& Target, const char* Key, TValue& Out)
    {
        Out = MakeNil();
        if (!L || !Key)
            return false;
        if (Target.tt == rbxbridge::LuaTNil || Target.tt == rbxbridge::LuaTBoolean ||
            Target.tt == rbxbridge::LuaTNumber || Target.tt == rbxbridge::LuaTString)
            return false;
        if (!rbxbridge::EnsureStack(L, 2))
            return false;

        const std::ptrdiff_t save = rbxbridge::TopOffset(L);
        if (!rbxbridge::PushString(L, Key))
        {
            rbxbridge::SetTopToOffset(L, save);
            return false;
        }

        TValue* keySlot = SlotAt(L, save);
        TValue* resultSlot = keySlot ? keySlot + 1 : nullptr;
        if (!keySlot || !resultSlot)
        {
            rbxbridge::SetTopToOffset(L, save);
            return false;
        }

        *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + rbxbridge::LStateTop) = resultSlot + 1;

        bool ok = false;
        try
        {
            rbxbridge::GetRuntime().gettable(L, &Target, keySlot, resultSlot);
            ok = true;
        }
        catch (...)
        {
            ok = false;
        }

        if (ok)
            Out = *resultSlot;
        rbxbridge::SetTopToOffset(L, save);
        return ok && Out.tt != rbxbridge::LuaTNil;
    }

    bool GetIndexAny(lua_State* L, const TValue& Target, int Index, TValue& Out)
    {
        Out = MakeNil();
        if (!L || Target.tt == rbxbridge::LuaTNil)
            return false;
        if (!rbxbridge::EnsureStack(L, 2))
            return false;

        const std::ptrdiff_t save = rbxbridge::TopOffset(L);
        if (!rbxbridge::PushInteger(L, Index))
        {
            rbxbridge::SetTopToOffset(L, save);
            return false;
        }

        TValue* keySlot = SlotAt(L, save);
        TValue* resultSlot = keySlot ? keySlot + 1 : nullptr;
        if (!keySlot || !resultSlot)
        {
            rbxbridge::SetTopToOffset(L, save);
            return false;
        }

        *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + rbxbridge::LStateTop) = resultSlot + 1;

        bool ok = false;
        try
        {
            rbxbridge::GetRuntime().gettable(L, &Target, keySlot, resultSlot);
            ok = true;
        }
        catch (...)
        {
            ok = false;
        }

        if (ok)
            Out = *resultSlot;
        rbxbridge::SetTopToOffset(L, save);
        return ok && Out.tt != rbxbridge::LuaTNil;
    }

    bool SetFieldValue(lua_State* L, std::uint64_t Table, const char* Key, const TValue& Value)
    {
        if (!Table || !Key)
            return false;
        return rbxbridge::SetField(L, Table, Key, &Value);
    }

    bool SetFieldString(lua_State* L, std::uint64_t Table, const char* Key, const char* Text)
    {
        if (!Text)
            Text = "";
        const std::ptrdiff_t save = rbxbridge::TopOffset(L);
        if (!rbxbridge::PushString(L, Text))
        {
            rbxbridge::SetTopToOffset(L, save);
            return false;
        }
        TValue* value = SlotAt(L, save);
        const bool ok = value && SetFieldValue(L, Table, Key, *value);
        rbxbridge::SetTopToOffset(L, save);
        return ok;
    }

    bool SetFieldString(lua_State* L, std::uint64_t Table, const char* Key, const std::string& Text)
    {
        return SetFieldString(L, Table, Key, Text.c_str());
    }

    bool SetFieldInt(lua_State* L, std::uint64_t Table, const char* Key, int Value)
    {
        const std::ptrdiff_t save = rbxbridge::TopOffset(L);
        if (!rbxbridge::PushInteger(L, Value))
        {
            rbxbridge::SetTopToOffset(L, save);
            return false;
        }
        TValue* value = SlotAt(L, save);
        const bool ok = value && SetFieldValue(L, Table, Key, *value);
        rbxbridge::SetTopToOffset(L, save);
        return ok;
    }

    bool SetFieldBool(lua_State* L, std::uint64_t Table, const char* Key, bool Value)
    {
        TValue boolean{};
        boolean.value = Value ? 1u : 0u;
        boolean.tt = rbxbridge::LuaTBoolean;
        return SetFieldValue(L, Table, Key, boolean);
    }

    bool SetFieldNumber(lua_State* L, std::uint64_t Table, const char* Key, double Value)
    {
        return SetFieldValue(L, Table, Key, MakeNumber(Value));
    }

    bool SetIndexValue(lua_State* L, std::uint64_t Table, int Index, const TValue& Value)
    {
        if (!Table)
            return false;
        return rbxbridge::SetIndex(L, Table, Index, &Value);
    }

    bool ProtectedCall(lua_State* L, const TValue& Fn, const TValue* Args, int ArgCount, bool& Ok, TValue& Out)
    {
        Ok = false;
        Out = MakeNil();
        if (!L || Fn.tt != rbxbridge::LuaTFunction)
            return false;
        if (!rbxbridge::EnsureStack(L, ArgCount + 6))
            return false;

        TValue pcall;
        if (!rbxbridge::GetGlobal(L, "pcall", &pcall) || pcall.tt != rbxbridge::LuaTFunction)
            return false;

        const std::ptrdiff_t save = rbxbridge::TopOffset(L);
        TValue* slot = SlotAt(L, save);
        if (!slot)
            return false;

        slot[0] = pcall;
        slot[1] = Fn;
        for (int i = 0; i < ArgCount; ++i)
            slot[2 + i] = Args ? Args[i] : MakeNil();

        *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + rbxbridge::LStateTop) = slot + 2 + ArgCount;

        const bool called = rbxbridge::Call(L, slot, ArgCount + 1, 2);
        if (called)
        {
            Ok = slot[0].tt == rbxbridge::LuaTBoolean && slot[0].value != 0;
            Out = slot[1];
        }

        rbxbridge::SetTopToOffset(L, save);
        return called;
    }

    bool ProtectedCallPush(lua_State* L, const TValue& Fn, const TValue* Args, int ArgCount, bool& Ok)
    {
        Ok = false;
        if (!L || Fn.tt != rbxbridge::LuaTFunction)
            return false;
        if (!rbxbridge::EnsureStack(L, ArgCount + 6))
            return false;

        TValue pcall;
        if (!rbxbridge::GetGlobal(L, "pcall", &pcall) || pcall.tt != rbxbridge::LuaTFunction)
            return false;

        const std::ptrdiff_t save = rbxbridge::TopOffset(L);
        TValue* slot = SlotAt(L, save);
        if (!slot)
            return false;

        slot[0] = pcall;
        slot[1] = Fn;
        for (int i = 0; i < ArgCount; ++i)
            slot[2 + i] = Args ? Args[i] : MakeNil();

        *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + rbxbridge::LStateTop) = slot + 2 + ArgCount;

        const bool called = rbxbridge::Call(L, slot, ArgCount + 1, 2);
        if (!called)
        {
            rbxbridge::SetTopToOffset(L, save);
            return false;
        }

        Ok = slot[0].tt == rbxbridge::LuaTBoolean && slot[0].value != 0;
        if (!Ok)
        {
            rbxbridge::SetTopToOffset(L, save);
            return false;
        }

        slot[0] = slot[1];
        rbxbridge::SetTopToOffset(L, save + static_cast<std::ptrdiff_t>(sizeof(TValue)));
        return true;
    }

    std::string StringValue(const TValue& Value)
    {
        if (Value.tt != rbxbridge::LuaTString || !Value.value)
            return {};
        std::uint32_t length = 0;
        if (!rbxbridge::ReadMemory(reinterpret_cast<const void*>(Value.value + 0x14), &length, sizeof(length)))
            return {};
        if (length > 64u * 1024u * 1024u)
            return {};
        std::string text(length, (char)0);
        if (length == 0)
            return text;
        if (!rbxbridge::ReadMemory(reinterpret_cast<const void*>(Value.value + 0x18), text.data(), length))
            return {};
        return text;
    }

    double NumberValue(const TValue& Value, double Fallback)
    {
        if (Value.tt != rbxbridge::LuaTNumber)
            return Fallback;
        double number = Fallback;
        std::memcpy(&number, &Value.value, sizeof(number));
        return number;
    }

    bool BoolValue(const TValue& Value, bool Fallback)
    {
        if (Value.tt == rbxbridge::LuaTBoolean)
            return Value.value != 0;
        if (Value.tt == rbxbridge::LuaTNumber)
            return NumberValue(Value, 0.0) != 0.0;
        if (Value.tt == rbxbridge::LuaTNil)
            return false;
        return Fallback;
    }

    bool IsTable(const TValue& Value)
    {
        return Value.tt == rbxbridge::LuaTTable && Value.value != 0;
    }

    bool IsFunction(const TValue& Value)
    {
        return Value.tt == rbxbridge::LuaTFunction && Value.value != 0;
    }

    bool IsString(const TValue& Value)
    {
        return Value.tt == rbxbridge::LuaTString && Value.value != 0;
    }

    bool IsNil(const TValue& Value)
    {
        return Value.tt == rbxbridge::LuaTNil;
    }
}
