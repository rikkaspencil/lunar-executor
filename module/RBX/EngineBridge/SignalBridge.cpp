#include <RBX/EngineBridge/EngineBridge.hpp>

#include <cstring>

namespace rbxbridge
{
    namespace
    {
        constexpr int kMaxWalkedConnections = 512;

        bool SafeWriteEnabled(std::uintptr_t node, std::uint64_t enabled)
        {
            if (!node)
                return false;
            std::uint64_t current = 0;
            if (!ReadMemory(reinterpret_cast<const void*>(node + 0x20), &current, sizeof(current)))
                return false;
            __try
            {
                *reinterpret_cast<std::uint64_t*>(node + 0x20) = enabled;
                return true;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return false;
            }
        }

        std::uintptr_t ReadWeakCandidate(std::uintptr_t slotWrapper)
        {
            if (!slotWrapper)
                return 0;

            const std::uintptr_t offsets[] = { 0x68, 0x38, 0x48 };
            for (std::uintptr_t offset : offsets)
            {
                const std::uintptr_t candidate = ReadPointer(slotWrapper + offset);
                if (candidate && ReadPointer(candidate + 0x28))
                    return candidate;
            }
            return 0;
        }

        std::uintptr_t FindWeakObject(std::uintptr_t node)
        {
            if (!node)
                return 0;

            const std::uintptr_t slotWrapper = ReadPointer(node + 0x30);
            const std::uintptr_t slotWrapperSelf = ReadPointer(node + 0x38);

            std::uintptr_t weak = 0;
            if (slotWrapper)
            {
                if (slotWrapperSelf && slotWrapper == slotWrapperSelf + 0x18)
                {
                    weak = ReadWeakCandidate(slotWrapper);
                }
                else
                {
                    const std::uintptr_t chain = ReadPointer(node + 0x68);
                    const std::uintptr_t chainedSlot = chain ? ReadPointer(chain + 0x08) : 0;
                    weak = ReadWeakCandidate(chainedSlot);
                }
                if (!weak)
                    weak = ReadWeakCandidate(slotWrapper);
            }
            return weak;
        }

        bool RegistryValue(lua_State* L, int reference, TValue* out)
        {
            if (!L || reference <= 0 || !out)
                return false;

            void* global = GlobalState(L);
            if (!global)
                return false;

            const std::uintptr_t registry = ReadPointer(reinterpret_cast<std::uintptr_t>(global) + GlobalRegistryPtr);
            if (!registry)
                return false;

            TValue table{ registry, 0, LuaTTable };
            return GetIndex(L, &table, reference, out) && out->tt == LuaTFunction;
        }

        bool PushNil(lua_State* L)
        {
            TValue nil{};
            return PushValue(L, nil);
        }

        bool ConnectionFromArgument(lua_State* L, std::uintptr_t* out)
        {
            TValue* self = Argument(L, 1);
            if (!self || self->tt != LuaTTable)
                return false;

            TValue object;
            if (!GetField(L, self, "Object", &object) || object.tt != LuaTLightUserdata)
                return false;
            *out = object.value;
            return true;
        }

        void SetBoolean(lua_State* L, std::uint64_t table, const char* key, bool value)
        {
            TValue item{};
            item.value = value ? 1u : 0u;
            item.tt = LuaTBoolean;
            SetField(L, table, key, &item);
        }

        bool CopyMethod(lua_State* L, std::uint64_t table, const char* name)
        {
            TValue function;
            if (!GetInternal(L, name, &function) || function.tt != LuaTFunction)
                return false;
            return SetField(L, table, name, &function);
        }
    }

    bool ConnectionThread(std::uintptr_t node, lua_State** out)
    {
        if (!out)
            return false;
        *out = nullptr;

        const std::uintptr_t weak = FindWeakObject(node);
        if (!weak)
            return false;

        const std::uintptr_t thread = ReadPointer(weak + 0x28);
        if (!thread || !IsThreadPointer(thread))
            return false;

        *out = reinterpret_cast<lua_State*>(thread);
        return true;
    }

    bool ResolveConnectionHandler(lua_State* L, std::uintptr_t node, TValue* out)
    {
        if (!L || !node || !out)
            return false;

        void* global = GlobalState(L);
        if (!global)
            return false;

        const std::uintptr_t weak = FindWeakObject(node);
        if (weak && IsThreadPointer(ReadPointer(weak + 0x28)))
        {
            const std::uintptr_t thread = ReadPointer(weak + 0x28);
            const void* threadGlobal = reinterpret_cast<const void*>(ReadPointer(thread + 0x68));
            if (threadGlobal == global)
            {
                const int reference = static_cast<int>(ReadU32(weak + 0x34));
                if (RegistryValue(L, reference, out))
                    return true;
                const int baseReference = static_cast<int>(ReadU32(weak));
                if (RegistryValue(L, baseReference, out))
                    return true;
            }
        }

        const std::uintptr_t slotWrapper = ReadPointer(node + 0x30);
        if (slotWrapper)
        {
            const std::uintptr_t thread = ReadPointer(slotWrapper + 0x28);
            if (thread && IsThreadPointer(thread))
            {
                const void* threadGlobal = reinterpret_cast<const void*>(ReadPointer(thread + 0x68));
                if (threadGlobal == global)
                {
                    const int reference = static_cast<int>(ReadU32(slotWrapper + 0x34));
                    if (RegistryValue(L, reference, out))
                        return true;
                }
            }
        }

        return false;
    }

    int CollectConnections(lua_State* L, const TValue* signal, std::uintptr_t* nodes, int maxNodes)
    {
        if (!L || !signal || signal->tt != LuaTUserdata || !nodes || maxNodes <= 0)
            return 0;

        const TValue signalCopy = *signal;
        TValue connect;
        if (!GetField(L, &signalCopy, "Connect", &connect) || connect.tt != LuaTFunction)
            return 0;

        TValue noop;
        if (!GetInternal(L, "__noop", &noop) || noop.tt != LuaTFunction)
            return 0;

        const std::ptrdiff_t save = TopOffset(L);
        if (!EnsureStack(L, 4))
            return 0;

        TValue* slot = StackTop(L);
        *slot = connect;
        TValue* first = slot + 1;
        *first = signalCopy;
        *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateTop) = first + 1;

        if (!PushValue(L, noop))
        {
            SetTopToOffset(L, save);
            return 0;
        }

        if (!Call(L, slot, 2, 1))
        {
            SetTopToOffset(L, save);
            return 0;
        }

        const TValue connection = *(StackTop(L) - 1);
        if (connection.tt != LuaTUserdata || !connection.value)
        {
            SetTopToOffset(L, save);
            return 0;
        }

        const std::uintptr_t sentinel = ReadPointer(static_cast<std::uintptr_t>(connection.value) + 16);
        if (!sentinel)
        {
            SetTopToOffset(L, save);
            return 0;
        }

        int count = 0;
        std::uintptr_t current = ReadPointer(sentinel + 0x10);
        for (int guard = 0; guard < kMaxWalkedConnections && current && current != sentinel && count < maxNodes; ++guard)
        {
            std::uint64_t scratch = 0;
            if (!ReadMemory(reinterpret_cast<const void*>(current), &scratch, sizeof(scratch)))
                break;
            nodes[count++] = current;
            current = ReadPointer(current + 0x10);
        }

        TValue disconnect;
        if (GetField(L, &connection, "Disconnect", &disconnect) && disconnect.tt == LuaTFunction)
        {
            TValue* disconnectSlot = StackTop(L);
            *disconnectSlot = disconnect;
            TValue* argument = disconnectSlot + 1;
            *argument = connection;
            *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateTop) = argument + 1;
            if (!Call(L, disconnectSlot, 1, 0))
            {
                SetTopToOffset(L, save);
                return count;
            }
        }

        SetTopToOffset(L, save);
        return count;
    }

    bool FireConnectionValues(lua_State* L, std::uintptr_t node, const TValue* args, int argc)
    {
        if (!L || !node)
            return false;

        TValue function;
        if (!ResolveConnectionHandler(L, node, &function))
            return false;

        const std::ptrdiff_t save = TopOffset(L);
        if (!EnsureStack(L, argc + 2))
        {
            SetTopToOffset(L, save);
            return false;
        }

        TValue* slot = StackTop(L);
        *slot = function;
        *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateTop) = slot + 1;

        for (int i = 0; i < argc; ++i)
        {
            if (!PushValue(L, args[i]))
            {
                SetTopToOffset(L, save);
                return false;
            }
        }

        if (!Call(L, slot, argc, 0))
        {
            SetTopToOffset(L, save);
            return false;
        }

        SetTopToOffset(L, save);
        return true;
    }

    bool BuildConnectionTable(lua_State* L, std::uintptr_t node, TValue* out)
    {
        if (!L || !node || !out)
            return false;
        if (!NewTable(L, out))
            return false;

        const std::uint64_t table = out->value;
        CopyMethod(L, table, "Fire");
        CopyMethod(L, table, "Disable");
        CopyMethod(L, table, "Enable");
        CopyMethod(L, table, "Disconnect");

        const std::uint64_t enabled = ReadPointer(node + 0x20);
        SetBoolean(L, table, "Enabled", enabled != 0);
        SetBoolean(L, table, "ForeignState", false);
        SetBoolean(L, table, "LuaConnection", true);

        TValue function;
        if (!ResolveConnectionHandler(L, node, &function))
            GetInternal(L, "__noop", &function);
        if (function.tt == LuaTFunction)
            SetField(L, table, "Function", &function);

        lua_State* thread = nullptr;
        if (ConnectionThread(node, &thread) && thread)
        {
            const std::uintptr_t threadGlobal = ReadPointer(reinterpret_cast<std::uintptr_t>(thread) + 0x68);
            if (threadGlobal == reinterpret_cast<std::uintptr_t>(GlobalState(L)))
            {
                TValue threadValue{ reinterpret_cast<std::uint64_t>(thread), 0, LuaTThread };
                SetField(L, table, "Thread", &threadValue);
            }
        }

        TValue object{};
        object.value = node;
        object.tt = LuaTLightUserdata;
        SetField(L, table, "Object", &object);

        return true;
    }

    int __cdecl ConnectionFire(lua_State* L)
    {
        std::uintptr_t node = 0;
        if (!ConnectionFromArgument(L, &node))
            return 0;

        const int argc = ArgumentCount(L) - 1;
        TValue args[32]{};
        const int copied = argc > 32 ? 32 : argc;
        for (int i = 0; i < copied; ++i)
        {
            TValue* value = Argument(L, i + 2);
            if (value)
                args[i] = *value;
        }

        FireConnectionValues(L, node, args, copied);
        return 0;
    }

    int __cdecl ConnectionDisable(lua_State* L)
    {
        std::uintptr_t node = 0;
        if (ConnectionFromArgument(L, &node))
            SafeWriteEnabled(node, 0);
        return 0;
    }

    int __cdecl ConnectionEnable(lua_State* L)
    {
        std::uintptr_t node = 0;
        if (ConnectionFromArgument(L, &node))
            SafeWriteEnabled(node, 1);
        return 0;
    }

    int __cdecl ConnectionDisconnect(lua_State* L)
    {
        std::uintptr_t node = 0;
        if (ConnectionFromArgument(L, &node))
        {
            SafeWriteEnabled(node, 0);
            __try
            {
                *reinterpret_cast<std::uint64_t*>(node + 0x30) = 0;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }
        }
        return 0;
    }

    int __cdecl GetConnections(lua_State* L)
    {
        TValue result;
        if (!NewTable(L, &result))
        {
            PushNil(L);
            return 1;
        }

        const std::ptrdiff_t resultTop = TopOffset(L);
        TValue* signal = Argument(L, 1);
        std::uintptr_t nodes[kMaxWalkedConnections]{};
        int count = 0;
        if (signal && signal->tt == LuaTUserdata)
            count = CollectConnections(L, signal, nodes, kMaxWalkedConnections);

        for (int i = 0; i < count; ++i)
        {
            SetTopToOffset(L, resultTop);
            TValue connection;
            if (!BuildConnectionTable(L, nodes[i], &connection))
                continue;
            SetIndex(L, result.value, i + 1, &connection);
        }

        SetTopToOffset(L, resultTop);
        return 1;
    }

    int __cdecl GetConnection(lua_State* L)
    {
        const int index = static_cast<int>(ArgumentNumber(L, 2, 0.0));
        if (index < 1)
        {
            PushNil(L);
            return 1;
        }

        TValue* signal = Argument(L, 1);
        std::uintptr_t nodes[kMaxWalkedConnections]{};
        int count = 0;
        if (signal && signal->tt == LuaTUserdata)
            count = CollectConnections(L, signal, nodes, kMaxWalkedConnections);

        if (index > count)
        {
            PushNil(L);
            return 1;
        }

        TValue connection;
        if (!BuildConnectionTable(L, nodes[index - 1], &connection))
        {
            PushNil(L);
            return 1;
        }
        return 1;
    }

    int __cdecl FireSignal(lua_State* L)
    {
        TValue* signal = Argument(L, 1);
        if (!signal || signal->tt != LuaTUserdata)
            return 0;

        const int argc = ArgumentCount(L) - 1;
        TValue args[32]{};
        const int copied = argc > 32 ? 32 : argc;
        for (int i = 0; i < copied; ++i)
        {
            TValue* value = Argument(L, i + 2);
            if (value)
                args[i] = *value;
        }

        std::uintptr_t nodes[kMaxWalkedConnections]{};
        const int count = CollectConnections(L, signal, nodes, kMaxWalkedConnections);
        for (int i = 0; i < count; ++i)
            FireConnectionValues(L, nodes[i], args, copied);

        return 0;
    }

    int __cdecl GetCallbackValue(lua_State* L)
    {
        TValue* firstArgument = Argument(L, 1);
        if (!firstArgument)
        {
            PushNil(L);
            return 1;
        }

        const TValue first = *firstArgument;

        if (first.tt == LuaTTable)
        {
            TValue function;
            if (GetField(L, &first, "Function", &function) && function.tt == LuaTFunction)
            {
                PushValue(L, function);
                return 1;
            }
            PushNil(L);
            return 1;
        }

        if (first.tt != LuaTUserdata)
        {
            PushNil(L);
            return 1;
        }

        char property[64]{};
        if (ArgumentStringCopy(L, 2, property, sizeof(property)) && property[0] != '\0')
        {
            TValue propertyValue;
            if (GetField(L, &first, property, &propertyValue))
            {
                if (propertyValue.tt == LuaTFunction)
                {
                    PushValue(L, propertyValue);
                    return 1;
                }
                if (propertyValue.tt == LuaTUserdata)
                {
                    if (!PushValue(L, propertyValue))
                    {
                        PushNil(L);
                        return 1;
                    }

                    std::uintptr_t nodes[kMaxWalkedConnections]{};
                    const int count = CollectConnections(L, &propertyValue, nodes, kMaxWalkedConnections);
                    TValue* top = StackTop(L);
                    *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateTop) = top - 1;
                    if (count > 0)
                    {
                        TValue function;
                        if (ResolveConnectionHandler(L, nodes[0], &function))
                        {
                            PushValue(L, function);
                            return 1;
                        }
                    }
                }
            }
        }

        std::uintptr_t nodes[kMaxWalkedConnections]{};
        const int count = CollectConnections(L, &first, nodes, kMaxWalkedConnections);
        if (count > 0)
        {
            TValue function;
            if (ResolveConnectionHandler(L, nodes[0], &function))
            {
                PushValue(L, function);
                return 1;
            }
        }

        PushNil(L);
        return 1;
    }
}