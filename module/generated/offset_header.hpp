// GENERATED FILE. Do not edit by hand.
// Generator: tools/offsetctl (resolve mode) + tools/offsetctl/gen-header.mjs
// Client: version-2c6fd5e09aaf4cfa (runtime image dump out/dump/host-52320.pe)
// Dump sha256: f18b5725f87d706578c0053efc15c51583b5892fc6e4ac495267ecb6592cc0f6
// PE fingerprint: 28465528be2fb741
// Old build: version-cec3ad5889b447cf (decrypted .text payload_new.bin, read only)
// External reference: https://offsets.imtheo.lol, version-2c6fd5e09aaf4cfa, RbxDumperV2 2.2.5, dumped 07:30 17/11/2026 GMT
// Runtime evidence: injector/probe-offsets/probe_offsets.cpp, logs out/live/runtime-probe-v1..v5.log, live client pid 52320 (2026-11-26)
// Verified symbols: 16 of 28; struct offsets are documented per entry.
// Runtime verification 2026-11-26 (live pid 52320): live prologues matched the dump for Print, ScriptContextResume,
//   GetLuaStateForInstance, luaD_throw, TaskDefer, DisconnectConnect, Luau_Execute, ClassDescriptor::GetProperty, GetCapabilities,
//   FireMouseClick, FireRightMouseClick, FireMouseHoverEnter, FireMouseHoverLeave. Live slots for FakeDataModelPointer (0x8E16368)
//   and TaskScheduler (0x8DA5D98) hold heap pointers and resolve to DataModel and 92 named jobs.
// OpcodeLookupTable resolved at runtime: RVA 0x72C97B0, 256 byte permutation, see module/generated/opcode_table.inc
// Still unresolved after the runtime pass: LuaVMLoad, CreateDataModel, CastArgs, FireTouchInterest,
//   InstanceBridge::Push, ClassDescriptor::GetPropertyData, FireProximityPrompt, GetTlsPointer, LuaO_NilObject,
//   LuaH_DummyNode, k_table, TaskSchedulerTargetFps, IdentityPtr. See docs/OFFSETS.md.
// Include only for the exact client build identified above.
#pragma once

#include <cstdint>

#define OFFSETCTL_CLIENT_VERSION_ID "version-2c6fd5e09aaf4cfa"
#define OFFSETCTL_DUMP_SHA256 "f18b5725f87d706578c0053efc15c51583b5892fc6e4ac495267ecb6592cc0f6"
#define OFFSETCTL_PE_FINGERPRINT "28465528be2fb741"
#define OFFSETCTL_STATIC_VERIFIED 1
#define OFFSETCTL_RESOLVED_COUNT 16
#define OFFSETCTL_SYMBOL_COUNT 28

static_assert(sizeof(void*) == 8, "offsetctl: PE32+ x64 client only");

namespace generated {
  inline constexpr char kClientVersionId[] = "version-2c6fd5e09aaf4cfa";
  inline constexpr char kDumpSha256[] = "f18b5725f87d706578c0053efc15c51583b5892fc6e4ac495267ecb6592cc0f6";
  inline constexpr char kPeFingerprint[] = "28465528be2fb741";

  inline constexpr std::uintptr_t Print = 0x1BF4F90ULL; // dump-match: masked multi-anchor, 0 mismatches, 480/512 body bytes, call referenced, int3 padded start
  inline constexpr std::uintptr_t OpcodeLookupTable = 0x72C97B0ULL; // runtime+static match: 256 byte permutation table read live on 2026-11-26; 36 rip-relative references in .text (Luau interpreter clusters 0x258Exxx and 0x259Bxxx); include module/generated/opcode_table.inc for the bytes
  inline constexpr std::uintptr_t Luau_Execute = 0x258E0C0ULL; // dump-match: 476/512 body bytes, call referenced, int3 padded start
  inline constexpr std::uintptr_t FakeDataModelPointer = 0x8E16368ULL; // imtheo-cited + dump-confirmed: site FakeDataModel.Pointer; dump slot holds heap pointer 0x1ABFBA1E4D0, old slot 0x8BCFD50 is zero
  inline constexpr std::uintptr_t ScriptContextResume = 0x41D21D0ULL; // dump-match: 17 byte prologue then frame 0x388 vs 0x3C8; 182/512 body bytes; call referenced; needs runtime smoke test
  inline constexpr std::uintptr_t GetLuaStateForInstance = 0x412F350ULL; // dump-match: same instruction shape with new member offsets 0x13D8->0x15E8 and 0x1B0->0x188; call referenced
  inline constexpr std::uintptr_t LuaVMLoad = 0x4123AB0ULL; // IDA 2026-11-26: magic-prefix loader wrapper sub_7FF65C2A3AB0 (bytecode string*, source string*, env)
  inline constexpr std::uintptr_t luaD_throw = 0x2551BB0ULL; // dump-match: 112/128 first 128 bytes, only rel32 changed, call referenced
  inline constexpr std::uintptr_t TaskDefer = 0x1613250ULL; // dump-match: 40 byte prologue identical then body diverged; call referenced; verify at runtime before relying on it
  inline constexpr std::uintptr_t CreateDataModel = 0x426BC70ULL; // unresolved: old value kept; old RVA starts 2 bytes into an instruction, no unambiguous new start
  inline constexpr std::uintptr_t CastArgs = 0x40ED3F0ULL; // unresolved: old value kept; prologue shared with many siblings, body diverged
  inline constexpr std::uintptr_t FireTouchInterest = 0x14DAC20ULL; // unresolved: old value kept; no anchor past the prologue
  inline constexpr std::uintptr_t DisconnectConnect = 0x41547C0ULL; // dump-match: 11 byte prologue, 227/512 body bytes, int3 padded start, indirect call site only
  inline constexpr std::uintptr_t InstanceBridge__Push = 0x417A040ULL; // unresolved: old value kept; candidate 0x41140D0 has 17 byte prologue then unrelated body
  inline constexpr std::uintptr_t ClassDescriptor__GetPropertyData = 0x29B8010ULL; // unresolved: old value kept; candidate 0x296B660 matches prologue and shape but body diverged
  inline constexpr std::uintptr_t ClassDescriptor__GetProperty = 0x1C2F7D0ULL; // dump-match: 64 byte exact prefix, 506/512 body bytes, call referenced
  inline constexpr std::uintptr_t GetCapabilities = 0x1C31460ULL; // dump-match: 11 byte prologue, 119/128 first 128 bytes, call referenced
  inline constexpr std::uintptr_t FireMouseClick = 0x3B3CAC0ULL; // dump-match: 487/512 body bytes, call referenced
  inline constexpr std::uintptr_t FireRightMouseClick = 0x3B3CC60ULL; // dump-match: 485/512 body bytes; pair separated by the 0x1A0 relative delta that both builds share
  inline constexpr std::uintptr_t FireMouseHoverEnter = 0x3B3E030ULL; // dump-match: 487/512 body bytes, call referenced
  inline constexpr std::uintptr_t FireMouseHoverLeave = 0x3B3E1D0ULL; // dump-match: 472/512 body bytes, call referenced
  inline constexpr std::uintptr_t FireProximityPrompt = 0x30E9D90ULL; // unresolved: old value kept; two candidates 0x3041E50 and 0x2FC3D70 share the prologue, cannot disambiguate statically
  inline constexpr std::uintptr_t RobloxThread__GetTlsPointer = 0x6BB0ULL; // unchanged: small TLS related constant, not an RVA
  inline constexpr std::uintptr_t LuaO_NilObject = 0x6504708ULL; // unresolved: old value kept; no build independent content signature
  inline constexpr std::uintptr_t LuaH_DummyNode = 0x6500E48ULL; // unresolved: old value kept; no build independent content signature
  inline constexpr std::uintptr_t k_table = 0x827B210ULL; // unresolved: old value kept; heap pointer slot, no content signature
  inline constexpr std::uintptr_t TaskSchedulerTargetFps = 0x83E7808ULL; // unresolved: old value kept; no unique signature
  inline constexpr std::uintptr_t Scheduler__TaskScheduler = 0x8DA5D98ULL; // imtheo-cited + dump-confirmed: site TaskScheduler.Pointer; dump slot holds heap pointer 0x1ABFB987400, old slot 0x8B79128 is zero
}

namespace generated_struct {
  inline constexpr std::uintptr_t DataModel_Children = 0x78ULL; // runtime refuted: *(DataModel+0x78) is 0x1AB821061F0 and *(that) is an .rdata pointer, not a child; the live children container is a 24 byte vector at DataModel+0x98 holding 5 shared_ptr service instances
  inline constexpr std::uintptr_t DataModel_GameLoaded = 0x5B8ULL; // imtheo-cited + runtime-observed: site DataModel.GameLoaded; live byte at DataModel+0x5B8 reads 0x1F; old value was 0x5D0
  inline constexpr std::uintptr_t DataModel_ScriptContext = 0x440ULL; // imtheo-cited, runtime refuted: site DataModel.ScriptContext; live read at DataModel+0x440 is 0 and the module chain DataModel+0x78 -> deref -> +0x440 lands in .rdata, so this needs a code level check
  inline constexpr std::uintptr_t DataModel_ClassDescriptor = 0x18ULL; // old value, unverified: class descriptor
  inline constexpr std::uintptr_t DataModel_FakeDataModelToDataModel = 0x1F8ULL; // imtheo-cited + runtime proven: site FakeDataModel.RealDataModel; live FakeDataModel+0x1F8 resolves an object whose class name is DataModel
  inline constexpr std::uintptr_t DataModel_ClassName = 0x8ULL; // imtheo-cited (unchanged): site Instance.ClassName
  inline constexpr std::uintptr_t signal_offsets_signature = 0x50ULL; // old value, unverified: signal signature
  inline constexpr std::uintptr_t connection_next = 0x10ULL; // old value, unverified: connection list next
  inline constexpr std::uintptr_t connection_enabled = 0x20ULL; // old value, unverified: connection enabled
  inline constexpr std::uintptr_t connection_slot_wrapper = 0x30ULL; // old value, unverified: slot wrapper pointer
  inline constexpr std::uintptr_t connection_slot_wrapper_self = 0x38ULL; // old value, unverified: slot wrapper self
  inline constexpr std::uintptr_t slot_wrapper_thread = 0x28ULL; // old value, unverified: lua thread
  inline constexpr std::uintptr_t slot_wrapper_function_id = 0x34ULL; // old value, unverified: function id
  inline constexpr std::uintptr_t slot_wrapper_weak_object_ref_fallback = 0x38ULL; // old value, unverified: weak ref fallback
  inline constexpr std::uintptr_t slot_wrapper_weak_object_ref = 0x68ULL; // old value, unverified: weak object ref
  inline constexpr std::uintptr_t slot_wrapper_weak_object_ref_legacy = 0x48ULL; // old value, unverified: legacy weak ref
  inline constexpr std::uintptr_t getter_chain = 0x68ULL; // old value, unverified: getter chain
  inline constexpr std::uintptr_t getter_self = 0x18ULL; // old value, unverified: getter self
  inline constexpr std::uintptr_t getter_container = 0x50ULL; // old value, unverified: getter container
  inline constexpr std::uintptr_t getter_container_thread = 0x28ULL; // old value, unverified: getter container thread
  inline constexpr std::uintptr_t signal_slot_is_once = 0xA5ULL; // old value, unverified: once flag
  inline constexpr std::uintptr_t Extras_RequireBypass = 0x975ULL; // old value, unverified: require bypass slot
  inline constexpr std::uintptr_t Extras_ScriptContextToResume = 0x8F0ULL; // old value, unverified: script context resume slot
  inline constexpr std::uintptr_t Scripts_LocalScriptByteCode = 0x180ULL; // old value, unverified: local script bytecode
  inline constexpr std::uintptr_t Scripts_ModuleScriptByteCode = 0x128ULL; // old value, unverified: module script bytecode
  inline constexpr std::uintptr_t Scripts_weak_thread_live = 0x20ULL; // old value, unverified: weak thread live
  inline constexpr std::uintptr_t Scripts_weak_thread_live_thread = 0x8ULL; // old value, unverified: weak thread live thread
  inline constexpr std::uintptr_t Scripts_weak_thread_node = 0x180ULL; // old value, unverified: weak thread node
  inline constexpr std::uintptr_t Scripts_weak_thread_ref = 0x8ULL; // old value, unverified: weak thread ref
  inline constexpr std::uintptr_t Properties_CallbackOffsetInDescriptor = 0x88ULL; // old value, unverified: callback descriptor offset
  inline constexpr std::uintptr_t Properties_CallbackOwnerOffset = 0x18ULL; // old value, unverified: callback owner
  inline constexpr std::uintptr_t Properties_CallbackFunctionOffset = 0x38ULL; // old value, unverified: callback function
  inline constexpr std::uintptr_t Properties_LiveThreadRefOffset = 0x18ULL; // old value, unverified: live thread ref
  inline constexpr std::uintptr_t Properties_CallbackThreadOffset = 0x28ULL; // old value, unverified: callback thread
  inline constexpr std::uintptr_t Properties_LuaStateGlobalOffset = 0x18ULL; // old value, unverified: lua state global
  inline constexpr std::uintptr_t Properties_FunctionRefIdOffset = 0x34ULL; // old value, unverified: function ref id
  inline constexpr std::uintptr_t Properties_HolderSelfOffset = 0x38ULL; // old value, unverified: holder self
  inline constexpr std::uintptr_t Properties_AlternateHolderAdjustment = 0x1F0ULL; // old value, unverified: alternate holder
  inline constexpr std::uintptr_t Instance_PropertyDescriptorBitFlags = 0x94ULL; // old value, unverified: descriptor flags
  inline constexpr std::uintptr_t Instance_Properties = 0x28ULL; // old value, unverified: properties pointer
  inline constexpr std::uintptr_t Instance_ScriptableMask = 0x10ULL; // old value, unverified: scriptable mask
  inline constexpr std::uintptr_t Instance_ClassDescriptor = 0x18ULL; // imtheo-cited + runtime proven: site Instance.ClassDescriptor; live instance+0x18 -> descriptor -> name resolves DataModel, Workspace, Part
  inline constexpr std::uintptr_t Instance_ClassName = 0x8ULL; // imtheo-cited + runtime proven: site Instance.ClassName; descriptor+0x8 is the class name C string used for every live class name
  inline constexpr std::uintptr_t Instance_Primitive = 0x178ULL; // imtheo-cited (unchanged): site Instance.Primitive
  inline constexpr std::uintptr_t Instance_Overlap = 0x1F8ULL; // old value, unverified: overlap
  inline constexpr std::uintptr_t Instance_Parent = 0x60ULL; // imtheo-cited + runtime proven: site Instance.Parent; live Workspace+0x60 equals the DataModel pointer; old value was 0x68
  inline constexpr std::uintptr_t Instance_Children = 0x70ULL; // imtheo-cited: site Instance.ChildrenStart; old value 0x78 was the container end
  inline constexpr std::uintptr_t Instance_Name = 0x70ULL; // old value, unverified: name pointer
  inline constexpr std::uintptr_t Instance_NameString = 0x8ULL; // old value, unverified: name string
  inline constexpr std::uintptr_t Raknet_RakPeer = 0x1E0ULL; // old value, unverified: rak peer
  inline constexpr std::uintptr_t Raknet_RakPeerVTableSize = 0x3E0ULL; // old value, unverified: rak peer vtable bytes
  inline constexpr std::uintptr_t Raknet_idx_Connect = 0xDULL; // old value, unverified: vtable index connect
  inline constexpr std::uintptr_t Raknet_idx_Send = 0x14ULL; // old value, unverified: vtable index send
  inline constexpr std::uintptr_t Raknet_idx_Receive = 0x19ULL; // old value, unverified: vtable index receive
  inline constexpr std::uintptr_t Scheduler_JobStart = 0xC8ULL; // imtheo-cited + runtime proven: site TaskScheduler.JobStart; live begin/end at +0xC8/+0xD0 bound 92 job pointers
  inline constexpr std::uintptr_t Scheduler_JobEnd = 0xD0ULL; // imtheo-cited + runtime proven: site TaskScheduler.JobEnd; 92 jobs
  inline constexpr std::uintptr_t Scheduler_JobTypeName = 0xF8ULL; // runtime proven: live job+0xF8 is a char* such as Heartbeat(Heartbeat;Ugc); site JobName 0x18 is a different field, a std::string holding the plain name
  inline constexpr std::uintptr_t Scheduler_Fps = 0xB0ULL; // runtime contradicted: site TaskScheduler.MaxFPS, but live TaskScheduler+0xB0 reads a double 0.004167 (1/240), which is not an FPS value; do not write an fps there without checking
  inline constexpr std::uintptr_t Render_RenderJobToRenderView = 0x1E0ULL; // old value, unverified: site DataModel.ToRenderView1 is 0x1D8, different chain, kept report only
  inline constexpr std::uintptr_t Render_RenderViewToRobloxDevice = 0x8ULL; // old value, unverified: render view to device
  inline constexpr std::uintptr_t Render_RobloxDeviceToSwapChain = 0x80ULL; // old value, unverified: device to swapchain
  inline constexpr std::uintptr_t Capabilities_Capabilities = 0x30ULL; // old value, unverified: capabilities
  inline constexpr std::uintptr_t BytecodeOffset_Pointer = 0x18ULL; // old value, unverified: bytecode pointer
  inline constexpr std::uintptr_t BytecodeOffset_Size = 0x28ULL; // old value, unverified: bytecode size
  inline constexpr std::uintptr_t DataModel_Workspace = 0x168ULL; // imtheo-cited: site DataModel.Workspace
  inline constexpr std::uintptr_t DataModel_ToRenderView1 = 0x1D8ULL; // imtheo-cited: site DataModel.ToRenderView1
  inline constexpr std::uintptr_t DataModel_PrimitiveCount = 0x430ULL; // imtheo-cited: site DataModel.PrimitiveCount
  inline constexpr std::uintptr_t Instance_NameContainer = 0x68ULL; // imtheo-cited: site Instance.NameContainer
  inline constexpr std::uintptr_t Scheduler_JobName = 0x18ULL; // imtheo-cited + runtime proven: site TaskScheduler.JobName; live job+0x18 is a std::string holding the plain job name
  inline constexpr std::uintptr_t DataModel_ChildrenStart = 0x98ULL; // runtime proven: live vector begin at DataModel+0x98, 16 byte shared_ptr elements, 5 service children in the observed state
  inline constexpr std::uintptr_t DataModel_ChildrenEnd = 0xA0ULL; // runtime proven: live vector end pointer at DataModel+0xA0
  inline constexpr std::uintptr_t DataModel_ChildrenCapacity = 0xA8ULL; // runtime proven: live vector capacity pointer at DataModel+0xA8
}