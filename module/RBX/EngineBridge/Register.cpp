#include <RBX/EngineBridge/EngineBridge.hpp>

namespace rbxbridge
{
    const LuaReg kAllRegs[] =
    {
        { "__noop", Noop },
        { "getconnections", GetConnections },
        { "get_signal_cons", GetConnections },
        { "getconnection", GetConnection },
        { "firesignal", FireSignal },
        { "getcallbackvalue", GetCallbackValue },
        { "Fire", ConnectionFire },
        { "Disable", ConnectionDisable },
        { "Enable", ConnectionEnable },
        { "Disconnect", ConnectionDisconnect },
        { "fireclickdetector", FireClickDetector },
        { "firetouchinterest", FireTouchInterest },
        { "fireproximityprompt", FireProximityPrompt },
        { nullptr, nullptr }
    };

    const LuaReg kSignalRegs[] =
    {
        { "getconnections", GetConnections },
        { "getconnection", GetConnection },
        { "firesignal", FireSignal },
        { "getcallbackvalue", GetCallbackValue },
        { "Fire", ConnectionFire },
        { "Disable", ConnectionDisable },
        { "Enable", ConnectionEnable },
        { "Disconnect", ConnectionDisconnect },
        { nullptr, nullptr }
    };

    const LuaReg kPublicRegs[] =
    {
        { "getconnections", GetConnections },
        { "get_signal_cons", GetConnections },
        { "getconnection", GetConnection },
        { "firesignal", FireSignal },
        { "getcallbackvalue", GetCallbackValue },
        { "fireclickdetector", FireClickDetector },
        { "firetouchinterest", FireTouchInterest },
        { "fireproximityprompt", FireProximityPrompt },
        { nullptr, nullptr }
    };
}

extern "C" void RegisterSignalsBridge(lua_State* L)
{
    if (!L)
        return;

    rbxbridge::Runtime& runtime = rbxbridge::GetRuntime();
    if (!runtime.ready)
        return;

    const int callerArguments = rbxbridge::ArgumentCount(L);
    rbxbridge::TValue targetCopy{};
    bool hasTarget = false;
    if (callerArguments > 0)
    {
        rbxbridge::TValue* target = rbxbridge::Argument(L, callerArguments);
        if (target && target->tt == rbxbridge::LuaTTable)
        {
            targetCopy = *target;
            hasTarget = true;
        }
    }

    runtime.luaL_register(L, "__rbxbridge_internal", rbxbridge::kAllRegs);

    if (hasTarget)
    {
        rbxbridge::TValue internal;
        if (!rbxbridge::GetGlobal(L, "__rbxbridge_internal", &internal) || internal.tt != rbxbridge::LuaTTable)
            return;

        for (const rbxbridge::LuaReg* entry = rbxbridge::kPublicRegs; entry->name; ++entry)
        {
            rbxbridge::TValue function;
            if (rbxbridge::GetField(L, &internal, entry->name, &function) && function.tt == rbxbridge::LuaTFunction)
                rbxbridge::SetField(L, targetCopy.value, entry->name, &function);
        }
        return;
    }

    runtime.luaL_register(L, "signals_bridge", rbxbridge::kPublicRegs);
}