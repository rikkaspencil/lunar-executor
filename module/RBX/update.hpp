#pragma once

#include <Windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <Roblox/Offsets.hpp>

// ---------------------------------------------------------------------------
// Generated offsets for the installed client build.
//
// tools/offsetctl resolves the function RVAs and struct offsets against a
// runtime image dump of the exact client build and writes
// module/generated/offset_header.hpp (version id + dump sha256 inside). When
// that header is present the resolved entries below are taken from it; when it
// is absent the previously recorded values are kept so the tree still builds.
// The generated header is owned by tools/offsetctl - never hand-edited here.
//
// A runtime self-check (RBX/offset_guard.hpp) validates every resolved address
// against the live host image and logs REFUSE instead of letting a stale build
// call into the wrong code.
// ---------------------------------------------------------------------------
#if defined(__has_include)
#  if __has_include("generated/offset_header.hpp")
#    include "generated/offset_header.hpp"
#    define LUNAR_GENERATED_OFFSETS 1
#  endif
#endif





struct lua_State;
struct YieldState;
struct YieldingLuaThread;

using LuaVMLoad_t = int(__fastcall*)(lua_State* thread, void* bytecode, const char* chunkName, int env);

#define REBASE(Address) (Address + reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)))

// Resolved RVA when the generated header is present, recorded fallback otherwise.
#if defined(LUNAR_GENERATED_OFFSETS)
#  define LUNAR_RVA(symbol, fallback) REBASE(generated::symbol)
#else
#  define LUNAR_RVA(symbol, fallback) REBASE(fallback)
#endif

struct LookupResult
{
    std::uint32_t index;
    std::uint8_t missing;
    std::uint8_t reserved[3];
};

namespace Offsets
{
    // RVAs below are resolved by tools/offsetctl against the installed client
    // (version-2c6fd5e09aaf4cfa). Symbols the resolver could not prove keep
    // their recorded old value inside the generated header; the runtime guard
    // (RBX/offset_guard.hpp) flags those on startup.
    const uintptr_t Print = LUNAR_RVA(Print, 0x1C65A30);
    const uintptr_t OpcodeLookupTable = LUNAR_RVA(OpcodeLookupTable, 0x6F7FC40);
    const uintptr_t ScriptContextResume = LUNAR_RVA(ScriptContextResume, 0x423C6F0);
    const uintptr_t GetLuaStateForInstance = LUNAR_RVA(GetLuaStateForInstance, 0x41921C0);
    const uintptr_t LuaVMLoad = LUNAR_RVA(LuaVMLoad, 0x4188AF0);
    inline uint64_t luaD_throw = LUNAR_RVA(luaD_throw, 0x259B470);

    const uintptr_t TaskDefer = LUNAR_RVA(TaskDefer, 0x4305390);
    const uintptr_t CreateDataModel = LUNAR_RVA(CreateDataModel, 0x426BC70);

    namespace reflections
    {
        const uintptr_t CastArgs = LUNAR_RVA(CastArgs, 0x40ED3F0);
    }

    namespace Properties
    {
        const uintptr_t CallbackOffsetInDescriptor = 0x88;
        const uintptr_t CallbackOwnerOffset = 0x18;
        const uintptr_t CallbackFunctionOffset = 0x38;
        const uintptr_t LiveThreadRefOffset = 0x18;
        const uintptr_t CallbackThreadOffset = 0x28;
        const uintptr_t LuaStateGlobalOffset = 0x18;
        const uintptr_t FunctionRefIdOffset = 0x34;
        const uintptr_t HolderSelfOffset = 0x38;
        const uintptr_t AlternateHolderAdjustment = 0x1F0;
    }

    namespace Signals
    {
        const uintptr_t FireTouchInterest = LUNAR_RVA(FireTouchInterest, 0x14DAC20);
        const uintptr_t DisconnectConnect = LUNAR_RVA(DisconnectConnect, 0x41547C0);
    }

    namespace Flags
    {
         const uintptr_t FireMouseClick = LUNAR_RVA(FireMouseClick, 0x3BC8C60);
         const uintptr_t FireRightMouseClick = LUNAR_RVA(FireRightMouseClick, 0x3BC8E00);
         const uintptr_t FireMouseHoverEnter = LUNAR_RVA(FireMouseHoverEnter, 0x3BCA250);
         const uintptr_t FireMouseHoverLeave = LUNAR_RVA(FireMouseHoverLeave, 0x3BCA3F0);
         const uintptr_t FireProximityPrompt = LUNAR_RVA(FireProximityPrompt, 0x30E9D90);
         const uintptr_t TaskSchedulerTargetFps = LUNAR_RVA(TaskSchedulerTargetFps, 0x83E7808);
    }
    namespace Luau
    {
        const uintptr_t Luau_Execute = LUNAR_RVA(Luau_Execute, 0x25CB0D0);
    }

    namespace DataModel
    {
        // TODO(offset wiring): imtheo 17/11/2026 lists Instance.ChildrenStart = 0x70 and
        // ChildrenEnd = 0x78. The module reads *(DataModel + 0x78) as if it were the start,
        // which under the site layout is the container end. Not proven for this build, so
        // the old value is kept until a runtime probe decides the container shape.
        const uintptr_t Children = 0x78;
        // imtheo 17/11/2026 + dump (version-2c6fd5e09aaf4cfa): GameLoaded moved 0x5D0 -> 0x5B8
        const uintptr_t GameLoaded = 0x5B8;
        // imtheo 17/11/2026 + dump: ScriptContext unchanged at 0x440
        const uintptr_t ScriptContext = 0x440;
        const uintptr_t ClassDescriptor = 0x18;
        // imtheo 17/11/2026 + dump: FakeDataModel.RealDataModel unchanged at 0x1F8
        const uintptr_t FakeDataModelToDataModel = 0x1F8;
        inline constexpr uintptr_t ClassName = 0x8;
        // imtheo 17/11/2026 + dump: FakeDataModel.Pointer, old slot 0x8BCFD50 is zero in the
        // new image while the new slot holds a live heap pointer
        const uintptr_t FakeDataModelPointer = LUNAR_RVA(FakeDataModelPointer, 0x8BCFD50);

    }

    namespace signal_offsets
    {
        constexpr uintptr_t signature = 0x50;

        namespace connection
        {
            constexpr uintptr_t next = 0x10;
            constexpr uintptr_t enabled = 0x20;
            constexpr uintptr_t slot_wrapper = 0x30;
            constexpr uintptr_t slot_wrapper_self = 0x38;
        }

        namespace slot_wrapper
        {
            constexpr uintptr_t thread = 0x28;
            constexpr uintptr_t function_id = 0x34;
            constexpr uintptr_t weak_object_ref_fallback = 0x38;
            constexpr uintptr_t weak_object_ref = 0x68;
            constexpr uintptr_t weak_object_ref_legacy = 0x48;
        }

        namespace getter
        {
            constexpr uintptr_t chain = 0x68;
            constexpr uintptr_t self = 0x18;
            constexpr uintptr_t container = 0x50;
            constexpr uintptr_t container_thread = 0x28;
        }
    }

    namespace Connection
    {
        inline constexpr uintptr_t enabled = 0x20;
        inline constexpr uintptr_t next = 0x10;
        inline constexpr uintptr_t slot_wrapper = 0x30;
        inline constexpr uintptr_t slot_wrapper_self = 0x38;
    }

    namespace SlotWrapper
    {
        inline constexpr uintptr_t function_id = 0x34;
        inline constexpr uintptr_t thread = 0x28;
        inline constexpr uintptr_t weak_object_ref = 0x68;
    }

    namespace connection = signal_offsets::connection;
    namespace slot_wrapper = signal_offsets::slot_wrapper;

    namespace signal_slot
    {
        inline constexpr uintptr_t is_once = 0xA5;
    }

    namespace Extras
    {
        const uintptr_t k_table = LUNAR_RVA(k_table, 0x827B210);
    }

    namespace ExtraSpace
    {
        const uintptr_t RequireBypass = 0x975;
        const uintptr_t ScriptContextToResume = 0x8F0;
    }

    namespace Scripts
    {
        const uintptr_t LocalScriptByteCode = 0x180;
        const uintptr_t ModuleScriptByteCode = 0x128;
    
            inline constexpr uintptr_t weak_thread_live = 0x20;
            inline constexpr uintptr_t weak_thread_live_thread = 0x8;
            inline constexpr uintptr_t weak_thread_node = 0x180;
            inline constexpr uintptr_t weak_thread_ref = 0x8;
     
 
    }

    namespace InstanceBridge
    {
        const uintptr_t Push = LUNAR_RVA(InstanceBridge__Push, 0x417A040);
    }


    namespace ClassDescriptor
    {
        const uintptr_t GetPropertyData = LUNAR_RVA(ClassDescriptor__GetPropertyData, 0x29B8010);
        const uintptr_t GetProperty = LUNAR_RVA(ClassDescriptor__GetProperty, 0x1CA05A0);
    }

    namespace RobloxThread
    {
        // Not emitted by offsetctl: heap pointer slot with no content signature. Kept at the
        // recorded old value and flagged as unresolved by the runtime guard.
        const uintptr_t IdentityPtr = REBASE(0x835AD38);
        // offsetctl records this as a TLS related constant, not a function RVA (0x6BB0).
        const uintptr_t GetTlsPointer = LUNAR_RVA(RobloxThread__GetTlsPointer, 0x6BB0);
    }

    namespace Scheduler
    {
        // imtheo 17/11/2026 + dump: TaskScheduler.Pointer, old slot 0x8B79128 is zero in the
        // new image while the new slot holds a live heap pointer
        const uintptr_t TaskScheduler = LUNAR_RVA(Scheduler__TaskScheduler, 0x8B79128);
        const uintptr_t JobStart = 0xC8;
        const uintptr_t JobEnd = 0xD0;
        const uintptr_t JobTypeName = 0xf8;
        const uintptr_t Fps = 0xB0;
    }

    namespace Render
    {
        const uintptr_t RenderJobToRenderView = 0x1E0;
        const uintptr_t RenderViewToRobloxDevice = 0x8;
        const uintptr_t RobloxDeviceToSwapChain = 0x80;
    }


    namespace Capabilities
    {
        const uintptr_t GetCapabilities = LUNAR_RVA(GetCapabilities, 0x1CA23E0);
        const uintptr_t Capabilities = 0x30;
    }
    namespace Instance
    {
        const uintptr_t PropertyDescriptorBitFlags = 0x94;
        const uintptr_t Properties = 0x28;
        const uintptr_t ScriptableMask = 0x10;
        const uintptr_t ClassDescriptor = 0x18;
        const uintptr_t ClassName = 0x8;
        const uintptr_t Primitive = 0x178;
        const uintptr_t Overlap = 0x1F8;
        const uintptr_t Parent = 0x68;
        const uintptr_t Children = 0x78;
        inline constexpr uintptr_t Name = 0x70;
        inline constexpr uintptr_t NameString = 0x8;
    }
    namespace Raknet
    {
        const uintptr_t RakPeer = 0x1E0;
        const uintptr_t RakPeerVTableSize = 0x3e0;
        const uintptr_t idx_Connect = 13;
        const uintptr_t idx_Send = 20;
        const uintptr_t idx_Receive = 25;

    }
}

namespace BytecodeOffset
{
    inline constexpr uintptr_t Pointer = 0x18;
    inline constexpr uintptr_t Size = 0x28;
    inline constexpr uintptr_t LocalScriptByteCode = 0x180;
    inline constexpr uintptr_t ModuleScriptByteCode = 0x128;

}

namespace Roblox
{
    inline uintptr_t* k_table = reinterpret_cast<uintptr_t*>(Offsets::Extras::k_table);
    inline auto Print = (uintptr_t(*)(int, const char*, ...))Offsets::Print;
    inline auto GetLuaStateForInstance = (lua_State * (__fastcall*)(uint64_t, uint64_t*, uint64_t*))Offsets::GetLuaStateForInstance;
    inline auto ScriptContextResume = (uint64_t(__fastcall*)(uint64_t, YieldState*, YieldingLuaThread**, uint32_t, uint8_t, uint64_t))Offsets::ScriptContextResume;

    inline LuaVMLoad_t LuaVMLoad = reinterpret_cast<LuaVMLoad_t>(Offsets::LuaVMLoad);

    namespace Signal
    {
        inline auto FireTouchInterest = (void(__fastcall*)(uintptr_t, uintptr_t, uintptr_t, bool, bool))Offsets::Signals::FireTouchInterest;
    }

    namespace InstanceBridge
    {
        inline auto UintPtr = (void(__fastcall*)(lua_State*, std::uintptr_t))Offsets::InstanceBridge::Push;
        inline auto SharedInstance = (void(__fastcall*)(lua_State*, std::shared_ptr<std::uintptr_t*>))Offsets::InstanceBridge::Push;
        inline auto Void = (void(__fastcall*)(lua_State*, void**))Offsets::InstanceBridge::Push;
        inline auto Void2 = (void(__fastcall*)(lua_State*, void*))Offsets::InstanceBridge::Push;
        inline auto Weak = (void(__fastcall*)(lua_State*, std::weak_ptr<std::uintptr_t>))Offsets::InstanceBridge::Push;
    }
    using InternT = std::uintptr_t(__fastcall*)(const char*);
    using FindBucketT = LookupResult * (__fastcall*)(std::uintptr_t, LookupResult*, const std::uintptr_t*, std::uint32_t);

    inline std::uintptr_t InternName(const char* name)
    {
        const auto function = reinterpret_cast<InternT>(Offsets::ClassDescriptor::GetPropertyData);
        return function(name);
    }

    inline LookupResult* FindBucket(std::uintptr_t table, LookupResult* output, const std::uintptr_t* key, std::uint32_t mode)
    {
        const auto function = reinterpret_cast<FindBucketT>(Offsets::ClassDescriptor::GetProperty);
        return function(table, output, key, mode);
    }
    using fireclick_t = void(__fastcall*)(void* clickDetector, float distance, void* player);
    inline auto FireMouseClick = reinterpret_cast<fireclick_t>(Offsets::Flags::FireMouseClick);
    inline auto FireRightMouseClick = reinterpret_cast<fireclick_t>(Offsets::Flags::FireRightMouseClick);

    using firehover_t = void(__fastcall*)(void* clickDetector, void* player);
    inline auto FireMouseHover = reinterpret_cast<firehover_t>(Offsets::Flags::FireMouseHoverEnter);
    inline auto FireMouseHoverLeave = reinterpret_cast<firehover_t>(Offsets::Flags::FireMouseHoverLeave);

    inline auto CastArgs = reinterpret_cast<uintptr_t(__fastcall*)(lua_State*, int, void*, bool, int)>(Offsets::reflections::CastArgs);
    inline auto GetCapabilities = (__int64(__fastcall*)(int*))Offsets::Capabilities::GetCapabilities;

    using TGetIdentityStruct = uintptr_t(__fastcall*)(uintptr_t);
    inline auto GetIdentityStruct = reinterpret_cast<TGetIdentityStruct>(Offsets::RobloxThread::GetTlsPointer);

    inline auto FireProximityPrompt = (void(__thiscall*)(uintptr_t))Offsets::Flags::FireProximityPrompt;
    inline auto FireTouchInterest = (void(__fastcall*)(uintptr_t, uintptr_t, uintptr_t, bool, bool))Offsets::Signals::FireTouchInterest;

    inline auto PushInstance = (void(__fastcall*)(lua_State*, void*))Offsets::InstanceBridge::Push;
    inline auto DisconnectConnection = (void(__fastcall*)(uintptr_t*))Offsets::Signals::DisconnectConnect;

    using GetPropertyT = uintptr_t(*)(uintptr_t, uintptr_t*);
    using GetPropertyDataT = uintptr_t(*)(uintptr_t, uintptr_t*);

    inline GetPropertyT GetProperty = reinterpret_cast<GetPropertyT>(Offsets::ClassDescriptor::GetProperty);
    inline GetPropertyDataT GetPropertyData = reinterpret_cast<GetPropertyDataT>(Offsets::ClassDescriptor::GetPropertyData);


    inline auto Void2 = reinterpret_cast<void(__fastcall*)(lua_State*, void*)>(Offsets::InstanceBridge::Push);

    using TaskDeferT = int(__fastcall*)(lua_State*);
    inline TaskDeferT TaskDefer = reinterpret_cast<TaskDeferT>(Offsets::TaskDefer);



}