#include <RBX/EngineBridge/ClosureBridge.hpp>

namespace
{
    using rbxbridge::LuaCFunction;
    using rbxbridge::LuaReg;

    const LuaReg kClosureBridgeRegs[] =
    {
        { "hookfunction", closurebridge::HookFunction },
        { "hookfunc", closurebridge::HookFunction },
        { "replaceclosure", closurebridge::HookFunction },
        { "restorefunction", closurebridge::RestoreFunction },
        { "isfunctionhooked", closurebridge::IsFunctionHooked },
        { "hookmetamethod", closurebridge::HookMetamethod },
        { "getrawmetatable", closurebridge::GetRawMetatable },
        { "newcclosure", closurebridge::NewCClosure },
        { "clonefunction", closurebridge::CloneFunction },
        { "newlclosure", closurebridge::CloneFunction },
        { "getnamecallmethod", closurebridge::GetNamecallMethod },
        { "setnamecallmethod", closurebridge::SetNamecallMethod },
        { "setreadonly", closurebridge::SetReadonly },
        { "isreadonly", closurebridge::IsReadonly },
        { "make_readonly", closurebridge::MakeReadonly },
        { "makereadonly", closurebridge::MakeReadonly },
        { "make_writeable", closurebridge::MakeWriteable },
        { "makewriteable", closurebridge::MakeWriteable },
        { nullptr, nullptr }
    };
}

// Registers the closure and metatable surface. Called by the module's entry point with the
// engine state. When the caller passed a table as the last argument (the convention used by
// RegisterSignalsBridge), the functions are copied into that table as well; otherwise the
// bridge table is published as the global closure_bridge.
extern "C" void RegisterClosureBridge(lua_State* L)
{
    if (!L)
        return;

    rbxbridge::Runtime& runtime = rbxbridge::GetRuntime();
    if (!runtime.ready)
        return;

    const int callerArguments = closurebridge::ArgumentCount(L);
    rbxbridge::TValue targetCopy{};
    bool hasTarget = false;
    if (callerArguments > 0)
    {
        rbxbridge::TValue* target = closurebridge::Argument(L, callerArguments);
        if (target && target->tt == rbxbridge::LuaTTable && target->value)
        {
            targetCopy = *target;
            hasTarget = true;
        }
    }

    const std::ptrdiff_t save = rbxbridge::TopOffset(L);

    runtime.luaL_register(L, "__rbxbridge_closure_internal", kClosureBridgeRegs);
    rbxbridge::SetTopToOffset(L, save);

    rbxbridge::TValue internal{};
    if (!rbxbridge::GetGlobal(L, "__rbxbridge_closure_internal", &internal) || internal.tt != rbxbridge::LuaTTable)
        return;

    if (hasTarget)
    {
        for (const LuaReg* entry = kClosureBridgeRegs; entry->name; ++entry)
        {
            rbxbridge::TValue function{};
            if (rbxbridge::GetField(L, &internal, entry->name, &function) && function.tt == rbxbridge::LuaTFunction)
                rbxbridge::SetField(L, targetCopy.value, entry->name, &function);
        }
        return;
    }

    runtime.luaL_register(L, "closure_bridge", kClosureBridgeRegs);
    rbxbridge::SetTopToOffset(L, save);
}
