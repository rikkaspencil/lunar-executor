#include <RBX/EngineBridge/ClosureBridge.hpp>

#include <cstdio>
#include <cstring>

namespace closurebridge
{
    namespace
    {
        constexpr int kMaxForwarders = 128;
        constexpr int kMaxArguments = 64;
        constexpr const char* kRegistryName = "__cbridge_registry";
        constexpr const char* kFactoryName = "__cbridge_factory";

        struct Forwarder
        {
            bool active;
            void* closure;
            TValue target;
        };

        Forwarder g_forwarders[kMaxForwarders];
        SRWLOCK g_forwardLock = SRWLOCK_INIT;
        unsigned long g_forwardSequence = 0;

        void* GlobalsTable(lua_State* L)
        {
            return *reinterpret_cast<void**>(reinterpret_cast<char*>(L) + LStateGlobals);
        }

        bool EnsureRegistry(lua_State* L, TValue* out)
        {
            if (!L || !out)
                return false;

            TValue existing{};
            if (rbxbridge::GetGlobal(L, kRegistryName, &existing) && existing.tt == TagTable && existing.value)
            {
                *out = existing;
                return true;
            }

            const std::ptrdiff_t save = rbxbridge::TopOffset(L);
            TValue created{};
            const bool built = rbxbridge::NewTable(L, &created) && created.tt == TagTable && created.value;
            if (built)
            {
                rbxbridge::SetField(L, reinterpret_cast<std::uint64_t>(GlobalsTable(L)), kRegistryName, &created);
            }
            rbxbridge::SetTopToOffset(L, save);

            if (!built)
                return false;
            *out = created;
            return true;
        }

        bool FindForwarder(void* closure, TValue* out)
        {
            for (int i = 0; i < kMaxForwarders; ++i)
            {
                if (g_forwarders[i].active && g_forwarders[i].closure == closure)
                {
                    *out = g_forwarders[i].target;
                    return true;
                }
            }
            return false;
        }

        Forwarder* ReserveForwarder()
        {
            for (int i = 0; i < kMaxForwarders; ++i)
            {
                if (!g_forwarders[i].active)
                    return &g_forwarders[i];
            }
            return nullptr;
        }

        // A C function must leave its results on L->base, not wherever the top happens to be,
        // so every failure path funnels through this instead of a bare PushString.
        int ReturnString(lua_State* L, const char* text)
        {
            if (!rbxbridge::PushString(L, text))
                return 0;

            TValue* base = StackBasePointer(L);
            TValue* top = StackTopPointer(L);
            if (!base || !top || top <= base)
                return 0;

            base[0] = top[-1];
            *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + Off::LTop) = base + 1;
            return 1;
        }

        int __cdecl ForwardDispatch(lua_State* L)
        {
            void* callInfo = nullptr;
            TValue* functionSlot = nullptr;
            if (!ReadField(L, Off::LCi, &callInfo, sizeof(callInfo)) || !callInfo ||
                !ReadField(callInfo, Off::CiFunc, &functionSlot, sizeof(functionSlot)) || !functionSlot)
            {
                return ReturnString(L, "closure_bridge: the running frame could not be identified");
            }

            TValue function = *functionSlot;
            void* self = function.tt == TagFunction ? reinterpret_cast<void*>(function.value) : nullptr;

            TValue target{};
            bool known = false;
            if (self)
            {
                AcquireSRWLockShared(&g_forwardLock);
                known = FindForwarder(self, &target);
                ReleaseSRWLockShared(&g_forwardLock);
            }

            if (!known)
                return ReturnString(L, "closure_bridge: forwarding closure has no registered target");

            const int count = ArgumentCount(L);
            if (count > kMaxArguments)
                return ReturnString(L, "closure_bridge: too many arguments for a forwarding closure");

            if (!rbxbridge::EnsureStack(L, count + 2))
                return ReturnString(L, "closure_bridge: the Lua stack could not grow for the forwarded call");

            // Push the target and its arguments above the incoming frame, so the arguments
            // stay reachable while anything can still allocate, then call there. The results
            // are moved down onto the frame base afterwards, which is where a C function must
            // return them from.
            TValue* base = StackBasePointer(L);
            TValue* callSlot = StackTopPointer(L);

            if (!rbxbridge::PushValue(L, target))
                return ReturnString(L, "closure_bridge: the forwarding target could not be pushed");
            for (int i = 0; i < count; ++i)
            {
                if (!rbxbridge::PushValue(L, base[i]))
                    return ReturnString(L, "closure_bridge: an argument could not be pushed");
            }

            const int status = rbxbridge::GetRuntime().pcall(L, count, -1, 0);

            TValue* resultsEnd = StackTopPointer(L);
            std::ptrdiff_t resultCount = resultsEnd - callSlot;
            if (resultCount < 0)
                resultCount = 0;
            if (status != 0 && resultCount == 0)
                resultCount = 1;

            if (resultCount > 0)
                std::memmove(base, callSlot, static_cast<std::size_t>(resultCount) * sizeof(TValue));
            *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + Off::LTop) = base + resultCount;

            // A failed protected call leaves the error object as the single result: the engine
            // raise entry is message-only, so the error is surfaced as a value.
            return static_cast<int>(resultCount);
        }

        bool CreateForwardingClosure(lua_State* L, const TValue& target, TValue* out)
        {
            if (!L || !out || target.tt != TagFunction || !target.value)
                return false;

            rbxbridge::Runtime& runtime = rbxbridge::GetRuntime();
            if (!runtime.ready)
                return false;

            LuaReg regs[2] =
            {
                { "f", &ForwardDispatch },
                { nullptr, nullptr }
            };

            const std::ptrdiff_t save = rbxbridge::TopOffset(L);
            runtime.luaL_register(L, kFactoryName, regs);
            rbxbridge::SetTopToOffset(L, save);

            TValue factory{};
            TValue closure{};
            if (!rbxbridge::GetGlobal(L, kFactoryName, &factory) || factory.tt != TagTable || !factory.value)
                return false;
            if (!rbxbridge::GetField(L, &factory, "f", &closure) || closure.tt != TagFunction || !closure.value)
                return false;

            const unsigned long id =
                static_cast<unsigned long>(InterlockedIncrement(reinterpret_cast<volatile LONG*>(&g_forwardSequence)));

            char key[48];
            std::snprintf(key, sizeof(key), "n%lu", id);
            const bool closureRooted = AnchorValue(L, key, closure);
            std::snprintf(key, sizeof(key), "t%lu", id);
            const bool targetRooted = AnchorValue(L, key, target);
            if (!closureRooted || !targetRooted)
                return false;

            Forwarder* record = nullptr;
            AcquireSRWLockExclusive(&g_forwardLock);
            record = ReserveForwarder();
            if (record)
            {
                record->active = true;
                record->closure = reinterpret_cast<void*>(closure.value);
                record->target = target;
            }
            ReleaseSRWLockExclusive(&g_forwardLock);

            if (!record)
                return false;

            *out = closure;
            return true;
        }
    }

    bool AnchorValue(lua_State* L, const char* key, const TValue& value)
    {
        if (!L || !key)
            return false;

        TValue registry{};
        if (!EnsureRegistry(L, &registry))
            return false;

        return rbxbridge::SetField(L, registry.value, key, &value);
    }

    int __cdecl NewCClosure(lua_State* L)
    {
        const TValue* target = Argument(L, 1);
        if (!target || target->tt != TagFunction)
            Raise(L, "newcclosure: function expected");

        TValue closure{};
        if (!CreateForwardingClosure(L, *target, &closure))
            Raise(L, "newcclosure: the engine closure factory could not produce a C closure");

        rbxbridge::PushValue(L, closure);
        return 1;
    }

    int __cdecl CloneFunction(lua_State* L)
    {
        const TValue* target = Argument(L, 1);
        if (!target || target->tt != TagFunction)
            Raise(L, "clonefunction: function expected");

        TValue closure{};
        if (!CreateForwardingClosure(L, *target, &closure))
            Raise(L, "clonefunction: the engine closure factory could not produce a forwarding closure");

        rbxbridge::PushValue(L, closure);
        return 1;
    }

    const LuaReg kFactoryRegs[] =
    {
        { "newcclosure", NewCClosure },
        { "newlclosure", CloneFunction },
        { "clonefunction", CloneFunction },
        { nullptr, nullptr }
    };
}
