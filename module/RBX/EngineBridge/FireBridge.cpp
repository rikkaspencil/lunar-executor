#include <RBX/EngineBridge/EngineBridge.hpp>

#include <cstring>

namespace rbxbridge
{
    namespace
    {
        using FireClickFn = void(__fastcall*)(void* clickDetector, float distance, void* player);
        using FireHoverFn = void(__fastcall*)(void* clickDetector, void* player);
        using FirePromptFn = void(__fastcall*)(std::uintptr_t prompt);

        std::uintptr_t InstanceArgument(lua_State* L, int index)
        {
            TValue* value = Argument(L, index);
            if (!value)
                return 0;
            return InstanceFromUserdata(value);
        }

        void* LocalPlayerArgument(lua_State* L)
        {
            TValue player;
            if (!GetLocalPlayer(L, &player))
                return nullptr;
            return reinterpret_cast<void*>(InstanceFromUserdata(&player));
        }

        void FirePartSignal(lua_State* L, const TValue* part, const char* eventName, const TValue* other)
        {
            if (!part || part->tt != LuaTUserdata)
                return;

            const TValue otherCopy = *other;

            TValue signal;
            if (!GetField(L, part, eventName, &signal) || signal.tt != LuaTUserdata)
                return;

            if (!PushValue(L, signal))
                return;

            std::uintptr_t nodes[512]{};
            const int count = CollectConnections(L, &signal, nodes, 512);
            for (int i = 0; i < count; ++i)
                FireConnectionValues(L, nodes[i], &otherCopy, 1);

            TValue* top = StackTop(L);
            *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateTop) = top - 1;
        }
    }

    int __cdecl FireClickDetector(lua_State* L)
    {
        const std::uintptr_t clickDetector = InstanceArgument(L, 1);
        if (!clickDetector || !InstanceIsClass(clickDetector, "ClickDetector"))
            return 0;

        const float distance = static_cast<float>(ArgumentNumber(L, 2, 0.0));

        char eventBuffer[64]{};
        if (!ArgumentStringCopy(L, 3, eventBuffer, sizeof(eventBuffer)) || eventBuffer[0] == '\0')
            std::strcpy(eventBuffer, "MouseClick");
        const char* eventName = eventBuffer;

        void* player = LocalPlayerArgument(L);
        Runtime& runtime = GetRuntime();
        if (!runtime.ready)
            return 0;

        if (std::strcmp(eventName, "RightMouseClick") == 0)
        {
            auto fire = reinterpret_cast<FireClickFn>(runtime.base + RBXBRIDGE_FIRE_RIGHT_MOUSE_CLICK_RVA);
            fire(reinterpret_cast<void*>(clickDetector), distance, player);
        }
        else if (std::strcmp(eventName, "MouseHoverEnter") == 0)
        {
            auto fire = reinterpret_cast<FireHoverFn>(runtime.base + RBXBRIDGE_FIRE_MOUSE_HOVER_ENTER_RVA);
            fire(reinterpret_cast<void*>(clickDetector), player);
        }
        else if (std::strcmp(eventName, "MouseHoverLeave") == 0)
        {
            auto fire = reinterpret_cast<FireHoverFn>(runtime.base + RBXBRIDGE_FIRE_MOUSE_HOVER_LEAVE_RVA);
            fire(reinterpret_cast<void*>(clickDetector), player);
        }
        else
        {
            auto fire = reinterpret_cast<FireClickFn>(runtime.base + RBXBRIDGE_FIRE_MOUSE_CLICK_RVA);
            fire(reinterpret_cast<void*>(clickDetector), distance, player);
        }

        return 0;
    }

    int __cdecl FireProximityPrompt(lua_State* L)
    {
        const std::uintptr_t prompt = InstanceArgument(L, 1);
        if (!prompt || !InstanceIsClass(prompt, "ProximityPrompt"))
            return 0;

        Runtime& runtime = GetRuntime();
        if (!runtime.ready)
            return 0;

        auto fire = reinterpret_cast<FirePromptFn>(runtime.base + RBXBRIDGE_FIRE_PROXIMITY_PROMPT_RVA);
        fire(prompt);
        return 0;
    }

    int __cdecl FireTouchInterest(lua_State* L)
    {
        TValue* firstArgument = Argument(L, 1);
        TValue* secondArgument = Argument(L, 2);
        if (!firstArgument || !secondArgument)
            return 0;

        const TValue first = *firstArgument;
        const TValue second = *secondArgument;
        const std::uintptr_t firstInstance = InstanceFromUserdata(&first);
        const std::uintptr_t secondInstance = InstanceFromUserdata(&second);
        if (!firstInstance || !secondInstance)
            return 0;

        const int toggle = ArgumentBoolean(L, 3) ? 1 : 0;
        const char* eventName = toggle ? "TouchEnded" : "Touched";

#ifdef RBXBRIDGE_HAS_FIRE_TOUCH_INTEREST
        const std::uintptr_t firstPrimitive = ReadPointer(firstInstance + 0x178);
        const std::uintptr_t secondPrimitive = ReadPointer(secondInstance + 0x178);
        if (firstPrimitive && secondPrimitive)
        {
            const std::uintptr_t overlap = ReadPointer(firstPrimitive + 0x1F8);
            if (overlap)
            {
                using FireTouchFn = void(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, bool, bool);
                auto fire = reinterpret_cast<FireTouchFn>(GetRuntime().base + RBXBRIDGE_FIRE_TOUCH_INTEREST_RVA);
                fire(overlap, firstPrimitive, secondPrimitive, toggle != 0, true);
            }
        }
#endif

        FirePartSignal(L, &first, eventName, &second);
        FirePartSignal(L, &second, eventName, &first);
        return 0;
    }

    const LuaReg kFireRegs[] =
    {
        { "fireclickdetector", FireClickDetector },
        { "firetouchinterest", FireTouchInterest },
        { "fireproximityprompt", FireProximityPrompt },
        { nullptr, nullptr }
    };
}