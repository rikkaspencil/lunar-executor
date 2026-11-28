#include <Utilitys/Globals.hpp>
#include <Utilitys/Log.hpp>
#include <Utilitys/Utils.hpp>
#include <RBX/execution/execution.hpp>
#include <RBX/environment/env.hpp>
#include <RBX/task_scheduler/task_scheduler.hpp>
#include <RBX/environment/yielding/yielding.hpp>
#include <RBX/environment/libs/raknet/raknet.hpp>
#include <Renderer/Renderer.hpp>
#include <RBX/environment/env.hpp>
#include <imgui/addons/imgui_notify.h>

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <imgui/backends/imgui_impl_dx11.h>
#include <imgui/backends/imgui_impl_win32.h>
#include <imgui/imgui.h>
#include <imgui/addons/TextEditor.h>
#include <imgui/imgui.h>
#include <Windows.h>
#include <tlhelp32.h>
#include <d3d11.h>
#include <imgui.h>

#include <chrono>
#include <string>

#include <imgui/imgui_internal.h>
namespace
{
	std::string LastSchedulerError;

	void ReportSchedulerError(const char* Message)
	{
		if (LastSchedulerError == Message)
			return;

		LastSchedulerError = Message;
		Roblox::Print(3, ("[Atlas] scheduler: %s"), Message);
		OutputDebugStringA(Message);
		OutputDebugStringA(("\n"));
	}
}

// ══════════════════════════════════════════════════════════════════════════════
// Identity / Capability Helpers
// ══════════════════════════════════════════════════════════════════════════════

void task_scheduler::SetProtoCapabilities(Proto* Root, uintptr_t* Capabilities)
{
	if (!Root)
		return;

	std::vector<Proto*> Pending{ Root };
	while (!Pending.empty())
	{
		Proto* Current = Pending.back();
		Pending.pop_back();
		if (!Current)
			continue;

		Current->userdata = Capabilities;
		if (Current->sizep < 0 || Current->sizep > 100000 || (!Current->p && Current->sizep != 0))
			continue;

		for (int Index = 0; Index < Current->sizep; ++Index)
			if (Current->p[Index])
				Pending.push_back(Current->p[Index]);
	}
}

void task_scheduler::SetThreadCapabilities(lua_State* L, int Level, uintptr_t Capabilities)
{
	if (!L || !L->userdata)
		return;

	L->userdata->identity = Level;
	L->userdata->capabilities = Capabilities;
}

void task_scheduler::SetIdentity(lua_State* Thread, int Identity, bool IsInstance)
{
	if (!Thread) {
		return;
	}
	if (!Thread->userdata) {
		return;
	}

	RobloxExtraSpace* basedData = reinterpret_cast<RobloxExtraSpace*>(Thread->userdata);
	basedData->identity = Identity;
	basedData->capabilities = Roblox::GetCapabilities(&Identity);

	if (IsInstance) {
		try {
			uintptr_t IdentityPointer = *reinterpret_cast<uintptr_t*>(Offsets::RobloxThread::IdentityPtr);
			if (!IdentityPointer || IdentityPointer > 0xFFFFFFFFFFFF) {
				return;
			}
			uintptr_t IdentityStructure = Roblox::GetIdentityStruct(IdentityPointer);
			if (!IdentityStructure) {
				return;
			}
			*reinterpret_cast<int32_t*>(IdentityStructure) = Identity;
			*reinterpret_cast<uintptr_t*>(IdentityStructure + Offsets::Capabilities::GetCapabilities) =
				Roblox::GetCapabilities(&Identity);
		}
		catch (...) {
		}
	}
}

// ══════════════════════════════════════════════════════════════════════════════
// DataModel / ScriptContext / LuaState Retrieval
// ══════════════════════════════════════════════════════════════════════════════

namespace
{
template <typename T>
bool SafeRead(uintptr_t Address, T& Out)
{
    SIZE_T Read = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(Address),
                              &Out, sizeof(T), &Read) == TRUE && Read == sizeof(T);
}

bool SafeReadName(uintptr_t Address, char* Out, size_t Size)
{
    SIZE_T Read = 0;
    if (!Address || Size < 2)
        return false;
    if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(Address),
                          Out, Size - 1, &Read) != TRUE || !Read)
        return false;
    Out[Size - 1] = 0;
    return Out[0] != 0;
}
}  // namespace

uintptr_t task_scheduler::GetDataModel()
{
	__try
	{
		uintptr_t FakeDataModel = *reinterpret_cast<uintptr_t*>(Offsets::DataModel::FakeDataModelPointer);
		if (!FakeDataModel)
			return 0;
		return *reinterpret_cast<uintptr_t*>(FakeDataModel + Offsets::DataModel::FakeDataModelToDataModel);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return 0;
	}
}

uintptr_t task_scheduler::GetScriptContext(uintptr_t DataModel)
{
    // Runtime proven 2026-11-26: DataModel children are a 24 byte vector of
    // shared_ptr<Instance> at +0x98 (begin) / +0xA0 (end), 16 bytes per element.
    // Walk it and match the ClassDescriptor name.
    if (DataModel)
    {
        uintptr_t Begin = 0;
        uintptr_t End = 0;
        if (SafeRead(DataModel + 0x98, Begin) && SafeRead(DataModel + 0xA0, End) &&
            Begin && End && Begin < End && (End - Begin) < 0x10000)
        {
            for (uintptr_t Cursor = Begin; Cursor + 0x10 <= End; Cursor += 0x10)
            {
                uintptr_t Instance = 0;
                if (!SafeRead(Cursor, Instance) || !Instance)
                    continue;
                uintptr_t Descriptor = 0;
                if (!SafeRead(Instance + 0x18, Descriptor) || !Descriptor)
                    continue;
                uintptr_t NamePtr = 0;
                if (!SafeRead(Descriptor + 0x8, NamePtr) || !NamePtr)
                    continue;
                char Name[32] = {};
                if (SafeReadName(NamePtr, Name, sizeof(Name)) &&
                    std::strcmp(Name, "ScriptContext") == 0)
                    return Instance;
            }
        }
    }

    // Fallback: WaitingHybridScriptsJob carries direct ScriptContext pointers at
    // +0x1C0 / +0x5B0 / +0xFB0 on this build (runtime probe 2026-11-26).
    uintptr_t Job = GetJobByTypeName("WaitingHybridScriptsJob");
    if (Job)
    {
        static const uintptr_t kScriptContextOffsets[] = { 0x1C0, 0x5B0, 0xFB0 };
        for (uintptr_t Offset : kScriptContextOffsets)
        {
            uintptr_t Candidate = 0;
            if (!SafeRead(Job + Offset, Candidate) || !Candidate)
                continue;
            uintptr_t Parent = 0;
            if (SafeRead(Candidate + 0x60, Parent) && DataModel && Parent != DataModel)
                continue;
            return Candidate;
        }
    }

    // Legacy children walk for older builds.
    if (DataModel)
    {
        uintptr_t Children = 0;
        uintptr_t FirstChild = 0;
        if (SafeRead(DataModel + Offsets::DataModel::Children, Children) && Children &&
            SafeRead(Children, FirstChild) && FirstChild)
        {
            uintptr_t Context = 0;
            if (SafeRead(FirstChild + Offsets::DataModel::ScriptContext, Context))
                return Context;
        }
    }
    return 0;
}

inline bool CheckMemory(uintptr_t address) {
	if (address < 0x10000 || address > 0x7FFFFFFFFFFF)
		return false;

	MEMORY_BASIC_INFORMATION mbi;
	if (VirtualQuery(reinterpret_cast<void*>(address), &mbi, sizeof(mbi)) == 0)
		return false;

	if (mbi.Protect & PAGE_NOACCESS || mbi.State != MEM_COMMIT)
		return false;

	return true;
}

inline lua_State* GetLuaStateForInstance(uintptr_t sc)
{
    if (!sc)
        return nullptr;

    // Offsets::GetLuaStateForInstance is the engine's own getter (verified live on
    // 2026-11-26: returns a valid lua_State head for the real game ScriptContext).
    uint64_t Identity = 0;
    uint64_t Script = 0;
    __try
    {
        return Roblox::GetLuaStateForInstance(sc, &Identity, &Script);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return nullptr;
    }
}

lua_State* task_scheduler::GetLuaState(uintptr_t ScriptContext, uintptr_t Identity, uintptr_t Script)
{
	return Roblox::GetLuaStateForInstance(ScriptContext, &Identity, &Script);
}

// ══════════════════════════════════════════════════════════════════════════════
// GetGameLoaded — reads raw GameLoaded state from DataModel
// ══════════════════════════════════════════════════════════════════════════════

static uint32_t GetGameLoaded(uintptr_t Datamodel)
{
	if (!Datamodel)
		return 0;
	__try
	{
		return *reinterpret_cast<uint32_t*>(Datamodel + Offsets::DataModel::GameLoaded);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return 0;
	}
}

// ══════════════════════════════════════════════════════════════════════════════
// Script Processing
// ══════════════════════════════════════════════════════════════════════════════

int ScriptsHandler(lua_State* L)
{
	lua_State* BoundExecutorThread = static_cast<lua_State*>(
		lua_touserdata(L, lua_upvalueindex(1)));
	if (!BoundExecutorThread || BoundExecutorThread != Shared::ExploitThread)
		return 0;

	// drain the whole queue each tick — one script per step made a batch
	// of N scripts cost N frames
	for (;;)
	{
		std::string Script;
		{
			std::lock_guard<std::mutex> lock(Shared::ExecutionRequestsMutex);
			if (Shared::ExecutionRequests.empty())
				break;
			Script = std::move(Shared::ExecutionRequests.front());
			Shared::ExecutionRequests.erase(Shared::ExecutionRequests.begin());
		}

		if (!Script.empty())
			Execution::ExecuteScript(BoundExecutorThread, std::move(Script));
	}

	Raknet::ProcessCallbacks(BoundExecutorThread);

	Yielding::RunYield();

	return 0;
}



void Reset()
{
	Shared::ExploitThread = nullptr;
	Shared::RobloxState = nullptr;
	Shared::ExecutorThreads.clear();
	Shared::StateGeneration.fetch_add(1);
	ImGuiToast toast(ImGuiToastType_Info, 5000);
	toast.set_title("Lunar");
	toast.set_content("Sucesfully Injected!");

	ImGui::InsertNotification(toast);
}

static bool EngineExecuteRaw(lua_State* L)
{
    __try
    {
        Roblox::Luau_Execute(L);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: engine execute threw 0x%lX", GetExceptionCode());
        return false;
    }
}

static bool RunMinimalScript(lua_State* L, const std::string& Script)
{
    if (!L || Script.empty())
        return false;
    const std::string Bytecode = Execution::CompileScript(Script);
    LOGF("TaskScheduler", "minimal: compiled %zu bytes", Bytecode.size());
    if (!Bytecode.empty() && static_cast<unsigned char>(Bytecode[0]) == 0)
    {
        char Text[220] = {};
        const size_t Copy = Bytecode.size() > 200 ? 200 : Bytecode.size();
        for (size_t k = 1; k < Copy; ++k)
            Text[k - 1] = (Bytecode[k] >= 32 && Bytecode[k] < 127) ? Bytecode[k] : '.';
        LOGF("TaskScheduler", "minimal: COMPILE ERROR blob: %s", Text);
    }
    const int Status = luau_load(L, "=minimal", Bytecode.c_str(), Bytecode.length(), 0);
    LOGF("TaskScheduler", "minimal: luau_load status=%d", Status);
    if (Status != LUA_OK)
        return false;
    if (!EngineExecuteRaw(L))
        return false;
    LOGF("TaskScheduler", "minimal: engine execute returned");
    return true;
}

static bool TryMinimalMode(lua_State* ExploitThread)
{
    char ModulePath[MAX_PATH] = {};
    HMODULE Self = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCSTR>(&TryMinimalMode), &Self) || !Self)
        return false;
    GetModuleFileNameA(Self, ModulePath, MAX_PATH);
    const std::filesystem::path Dir = std::filesystem::path(ModulePath).parent_path();
    if (!std::filesystem::exists(Dir / "minimode.txt"))
        return false;

    Shared::MinimalMode = true;
    LOGF("TaskScheduler", "init: MINIMAL MODE enabled");
    std::string Boot = "print('MINI_BOOT_OK')";
    {
        std::lock_guard<std::mutex> Lock(Shared::ExecutionRequestsMutex);
        if (!Shared::ExecutionRequests.empty())
        {
            Boot = std::move(Shared::ExecutionRequests.front());
            Shared::ExecutionRequests.erase(Shared::ExecutionRequests.begin());
        }
    }
    RunMinimalScript(ExploitThread, Boot);
    return true;
}

using MinimalLuaVMLoadFn = int(__fastcall*)(lua_State*, void*, const char*, int);
using MinimalTaskDeferFn = int(__fastcall*)(lua_State*);

static bool EngineLoadAndDeferRaw(lua_State* L, std::string& Bytecode)
{
    __try
    {
        const auto Load = reinterpret_cast<MinimalLuaVMLoadFn>(Offsets::LuaVMLoad);
        const int Status = Load(L, static_cast<void*>(&Bytecode), "=minimal", 0);
        LOGF("TaskScheduler", "minimal: engine luau_load status=%d", Status);
        if (Status != LUA_OK)
            return false;
        const auto Defer = reinterpret_cast<MinimalTaskDeferFn>(Offsets::TaskDefer);
        const int Result = Defer(L);
        LOGF("TaskScheduler", "minimal: TaskDefer returned %d", Result);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: engine load/defer threw 0x%lX", GetExceptionCode());
        return false;
    }
}

static bool TryMinimalEngineMode(lua_State* MainThread)
{
    if (!MainThread)
        return false;
    char ModulePath[MAX_PATH] = {};
    HMODULE Self = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCSTR>(&TryMinimalEngineMode), &Self) || !Self)
        return false;
    GetModuleFileNameA(Self, ModulePath, MAX_PATH);
    const std::filesystem::path Dir = std::filesystem::path(ModulePath).parent_path();
    if (!std::filesystem::exists(Dir / "minimode.txt"))
        return false;

    Shared::MinimalMode = true;
    LOGF("TaskScheduler", "init: MINIMAL ENGINE MODE (no thread, engine load+defer)");
    std::string Boot = "print('MINI_BOOT_OK')";
    {
        std::lock_guard<std::mutex> Lock(Shared::ExecutionRequestsMutex);
        if (!Shared::ExecutionRequests.empty())
        {
            Boot = std::move(Shared::ExecutionRequests.front());
            Shared::ExecutionRequests.erase(Shared::ExecutionRequests.begin());
        }
    }
    std::string Bytecode = Execution::CompileScript(Boot);
    LOGF("TaskScheduler", "minimal: compiled %zu bytes", Bytecode.size());
    EngineLoadAndDeferRaw(MainThread, Bytecode);
    return true;
}

static int LoadRawPOD(lua_State* L, void* Buffer, void* Source)
{
    __try
    {
        using LoadFn = int(__fastcall*)(lua_State*, void*, void*, int);
        const auto Load = reinterpret_cast<LoadFn>(Offsets::LuaVMLoad);
        return Load(L, Buffer, Source, 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: engine load threw 0x%lX", GetExceptionCode());
        return -1;
    }
}

static void DumpLoadError(lua_State* L)
{
        __try
        {
            const auto Top = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80);
            const auto Slot = Top - 16;
            const auto Value = *reinterpret_cast<unsigned long long*>(Slot);
            const auto Type = *reinterpret_cast<unsigned int*>(Slot + 12);
            LOGF("TaskScheduler", "minimal: error slot value=0x%llX type=%u", Value, Type);
            if (Type == 5 && Value)
            {
                const auto Bytes = reinterpret_cast<const unsigned char*>(Value);
                char Runs[4][192] = {};
                int RunCount = 0;
                int i = 0;
                while (i < 220 && RunCount < 4)
                {
                    if (Bytes[i] >= 32 && Bytes[i] < 127)
                    {
                        int j = i;
                        while (j < 220 && Bytes[j] >= 32 && Bytes[j] < 127 && (j - i) < 180) ++j;
                        if (j - i >= 6)
                        {
                            int n = j - i; if (n > 180) n = 180;
                            std::memcpy(Runs[RunCount], Bytes + i, n);
                            Runs[RunCount][n] = 0;
                            ++RunCount;
                        }
                        i = j;
                    }
                    else ++i;
                }
                for (int r = 0; r < RunCount; ++r)
                    LOGF("TaskScheduler", "minimal: error run: %s", Runs[r]);
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { LOGF("TaskScheduler", "minimal: error dump threw"); }
}

static volatile unsigned long long g_fault_rip = 0;
static volatile unsigned long long g_fault_addr = 0;
static volatile unsigned long long g_fault_rax = 0;
static volatile unsigned long long g_fault_rcx = 0;
static volatile unsigned long long g_fault_rdx = 0;
static volatile unsigned long long g_fault_access = 0;
static volatile unsigned long long g_fault_r15 = 0;
static volatile unsigned long long g_fault_p0 = 0;
static volatile unsigned long long g_fault_p1 = 0;
static volatile unsigned long long g_fault_p2 = 0;
static volatile unsigned long long g_fault_p3 = 0;
static volatile unsigned long long g_caps_probe_addr = 0;
static volatile unsigned char g_caps_probe_original = 0;
static volatile long g_caps_probe_count = 0;
static unsigned char g_loader_ctx[8][0x100] = {};
static volatile unsigned long long g_loader_ctx_ptrs[8] = {};
static volatile unsigned long long g_loader_ctx_ret[8] = {};
static volatile int g_loader_ctx_count = 0;
static volatile int g_loader_bp_armed = 0;
static volatile int g_step_active = 0;
static volatile int g_step_count = 0;

static void StepLogLine(const char* Text)
{
    HANDLE F = CreateFileA("<home>\\Documents\\<harness>\\<workspace>\\executor-rebuild\\out\\step-trace.log",
                           FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (F == INVALID_HANDLE_VALUE)
        return;
    DWORD W = 0;
    WriteFile(F, Text, (DWORD)strlen(Text), &W, nullptr);
    WriteFile(F, "\r\n", 2, &W, nullptr);
    CloseHandle(F);
}

static void StartSingleStep()
{
    HANDLE Thread = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, GetCurrentThreadId());
    if (!Thread)
    {
        LOGF("TaskScheduler", "minimal: OpenThread for stepping failed %lu", GetLastError());
        return;
    }
    CONTEXT Ctx = {};
    Ctx.ContextFlags = CONTEXT_CONTROL;
    if (!GetThreadContext(Thread, &Ctx))
    {
        LOGF("TaskScheduler", "minimal: GetThreadContext for stepping failed %lu", GetLastError());
        CloseHandle(Thread);
        return;
    }
    Ctx.EFlags |= 0x100; // trap flag
    g_step_active = 1;
    g_step_count = 0;
    const BOOL Ok = SetThreadContext(Thread, &Ctx);
    {
        char Armed[96] = {};
        _snprintf_s(Armed, sizeof(Armed), _TRUNCATE, "armed=%d err=%lu", Ok ? 1 : 0, Ok ? 0ul : GetLastError());
        StepLogLine(Armed);
    }
    CloseHandle(Thread);
}

static void VehLogToFile(PEXCEPTION_POINTERS Info)
{
    HANDLE F = CreateFileA("<home>\\Documents\\<harness>\\<workspace>\\executor-rebuild\\out\\veh-crash.log",
                           FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (F == INVALID_HANDLE_VALUE)
        return;
    char Line[256] = {};
    const int N = _snprintf_s(Line, sizeof(Line), _TRUNCATE,
        "exc=0x%lX rip=0x%llX addr=0x%llX access=%llu rax=0x%llX rcx=0x%llX rdx=0x%llX r8=0x%llX r9=0x%llX r12=0x%llX r13=0x%llX r14=0x%llX r15=0x%llX\r\n",
        static_cast<unsigned long>(Info->ExceptionRecord->ExceptionCode),
        static_cast<unsigned long long>(Info->ContextRecord->Rip),
        static_cast<unsigned long long>(Info->ExceptionRecord->ExceptionInformation[1]),
        static_cast<unsigned long long>(Info->ExceptionRecord->ExceptionInformation[0]),
        static_cast<unsigned long long>(Info->ContextRecord->Rax),
        static_cast<unsigned long long>(Info->ContextRecord->Rcx),
        static_cast<unsigned long long>(Info->ContextRecord->Rdx),
        static_cast<unsigned long long>(Info->ContextRecord->R8),
        static_cast<unsigned long long>(Info->ContextRecord->R9),
        static_cast<unsigned long long>(Info->ContextRecord->R12),
        static_cast<unsigned long long>(Info->ContextRecord->R13),
        static_cast<unsigned long long>(Info->ContextRecord->R14),
        static_cast<unsigned long long>(Info->ContextRecord->R15));
    DWORD W = 0;
    WriteFile(F, Line, (DWORD)N, &W, nullptr);
    CloseHandle(F);
}

static LONG CALLBACK FaultVeh(PEXCEPTION_POINTERS Info)
{
    if (Info->ExceptionRecord->ExceptionCode == EXCEPTION_SINGLE_STEP && g_loader_bp_armed && g_loader_ctx_count < 8)
    {
        auto Base = reinterpret_cast<unsigned long long>(GetModuleHandleW(nullptr));
        if (reinterpret_cast<unsigned long long>(Info->ExceptionRecord->ExceptionAddress) == Base + 0x25781D0)
        {
            const int Index = g_loader_ctx_count;
            g_loader_ctx_ptrs[Index] = static_cast<unsigned long long>(Info->ContextRecord->Rdx);
            __try { g_loader_ctx_ret[Index] = *reinterpret_cast<const unsigned long long*>(Info->ContextRecord->Rsp); } __except (EXCEPTION_EXECUTE_HANDLER) { g_loader_ctx_ret[Index] = 0; }
            __try
            {
                const auto Ctx = reinterpret_cast<const unsigned char*>(Info->ContextRecord->Rdx);
                if (Ctx)
                    std::memcpy(g_loader_ctx[Index], Ctx, 0x100);
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }
            g_loader_ctx_count = Index + 1;
            Info->ContextRecord->Dr0 = 0;
            Info->ContextRecord->Dr7 = 0;
            g_loader_bp_armed = 0; // one hit per arming; re-arm externally
            return EXCEPTION_CONTINUE_EXECUTION;
        }
    }
    if (Info->ExceptionRecord->ExceptionCode == EXCEPTION_SINGLE_STEP && g_step_active)
    {
        const auto Rip = static_cast<unsigned long long>(Info->ContextRecord->Rip);
        auto Base = reinterpret_cast<unsigned long long>(GetModuleHandleW(nullptr));
        char Line[128] = {};
        const bool Inside = Rip >= Base && Rip < Base + 0x9368000ull;
        _snprintf_s(Line, sizeof(Line), _TRUNCATE, "rip=0x%llX %s", Rip, Inside ? "image" : "other");
        StepLogLine(Line);
        ++g_step_count;
        if (g_step_count >= 5000)
        {
            Info->ContextRecord->EFlags &= ~0x100u;
            g_step_active = 0;
        }
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (g_caps_probe_addr && Info->ExceptionRecord->ExceptionCode == EXCEPTION_BREAKPOINT &&
        reinterpret_cast<unsigned long long>(Info->ExceptionRecord->ExceptionAddress) == g_caps_probe_addr)
    {
        const auto L = static_cast<unsigned long long>(Info->ContextRecord->Rcx);
        const auto Ctx = (L && L > 0x10000) ? *reinterpret_cast<unsigned long long*>(L + 0x48) : 0;
        const auto Mask = Ctx ? *reinterpret_cast<unsigned long long*>(Ctx + 0x48) : 0;
        LOGF("TaskScheduler", "engine: caps probe L=0x%llX ctx=0x%llX mask=0x%llX", L, Ctx, Mask);
        ++g_caps_probe_count;
        auto Target = reinterpret_cast<unsigned char*>(g_caps_probe_addr);
        DWORD Old = 0;
        VirtualProtect(Target, 16, PAGE_EXECUTE_READWRITE, &Old);
        Target[0] = g_caps_probe_original;
        VirtualProtect(Target, 16, Old, &Old);
        FlushInstructionCache(GetCurrentProcess(), Target, 16);
        Info->ContextRecord->EFlags |= 0x100u;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (g_caps_probe_addr && Info->ExceptionRecord->ExceptionCode == EXCEPTION_SINGLE_STEP &&
        reinterpret_cast<unsigned long long>(Info->ExceptionRecord->ExceptionAddress) != 0 &&
        g_caps_probe_original && reinterpret_cast<unsigned char*>(Info->ExceptionRecord->ExceptionAddress) == reinterpret_cast<unsigned char*>(g_caps_probe_addr))
    {
        auto Target = reinterpret_cast<unsigned char*>(g_caps_probe_addr);
        DWORD Old = 0;
        VirtualProtect(Target, 16, PAGE_EXECUTE_READWRITE, &Old);
        Target[0] = 0xCC;
        VirtualProtect(Target, 16, Old, &Old);
        FlushInstructionCache(GetCurrentProcess(), Target, 16);
        Info->ContextRecord->EFlags &= ~0x100u;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (static_cast<unsigned long>(Info->ExceptionRecord->ExceptionCode) >= 0x80000000ul && Info->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP && g_fault_rip == 0)
    {
        VehLogToFile(Info);
        g_fault_rip = Info->ContextRecord->Rip;
        g_fault_addr = static_cast<unsigned long long>(Info->ExceptionRecord->ExceptionInformation[1]);
        g_fault_access = static_cast<unsigned long long>(Info->ExceptionRecord->ExceptionInformation[0]);
        g_fault_rax = Info->ContextRecord->Rax;
        g_fault_rcx = Info->ContextRecord->Rcx;
        g_fault_rdx = Info->ContextRecord->Rdx;
        g_fault_r15 = Info->ContextRecord->R15;
        if (Info->ExceptionRecord->NumberParameters > 0) g_fault_p0 = static_cast<unsigned long long>(Info->ExceptionRecord->ExceptionInformation[0]);
        if (Info->ExceptionRecord->NumberParameters > 1) g_fault_p1 = static_cast<unsigned long long>(Info->ExceptionRecord->ExceptionInformation[1]);
        if (Info->ExceptionRecord->NumberParameters > 2) g_fault_p2 = static_cast<unsigned long long>(Info->ExceptionRecord->ExceptionInformation[2]);
        if (Info->ExceptionRecord->NumberParameters > 3) g_fault_p3 = static_cast<unsigned long long>(Info->ExceptionRecord->ExceptionInformation[3]);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static void PatchBytecodeAuth()
{
    // Auth helper is left untouched so its side work runs. Only the expected value it is compared
    // against is changed: the loader does "mov edi,1" then "cmp eax,edi" and treats "!=" as valid.
    // Our unsigned bytecode makes the helper return 1, so make the expected value 0 instead of 1.
    static std::atomic_bool Patched{ false };
    if (Patched.exchange(true))
        return;
    AddVectoredExceptionHandler(1, FaultVeh);
    auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    if (!Base)
        return;

    auto Target = Base + 0x41CDD50; // auth helper
    DWORD OldH = 0;
    if (VirtualProtect(Target, 0x10, PAGE_EXECUTE_READWRITE, &OldH))
    {
        Target[0] = 0xB8; Target[1] = 0x01; Target[2] = 0x00; Target[3] = 0x00;
        Target[4] = 0x00; Target[5] = 0xC3;
        VirtualProtect(Target, 0x10, OldH, &OldH);
        FlushInstructionCache(GetCurrentProcess(), Target, 0x10);
    }
    auto Expected = Base + 0x2578224; // mov edi, 1
    DWORD Old = 0;
    if (VirtualProtect(Expected, 0x10, PAGE_EXECUTE_READWRITE, &Old))
    {
        unsigned char Before[5] = {};
        std::memcpy(Before, Expected, 5);
        Expected[1] = 0x00; // mov edi, 0
        Expected[2] = 0x00;
        Expected[3] = 0x00;
        Expected[4] = 0x00;
        VirtualProtect(Expected, 0x10, Old, &Old);
        FlushInstructionCache(GetCurrentProcess(), Expected, 0x10);
        LOGF("TaskScheduler", "minimal: expected-value patch %02X %02X %02X %02X %02X -> %02X %02X %02X %02X %02X",
             Before[0], Before[1], Before[2], Before[3], Before[4],
             Expected[0], Expected[1], Expected[2], Expected[3], Expected[4]);
    }

    // Restore the natural branch (jnz success) in case a previous build forced it.
    auto Branch = Base + 0x25783C0;
    DWORD Old2 = 0;
    if (VirtualProtect(Branch, 0x10, PAGE_EXECUTE_READWRITE, &Old2))
    {
        Branch[0] = 0xEB;
        Branch[1] = 0x5A;
        VirtualProtect(Branch, 0x10, Old2, &Old2);
        FlushInstructionCache(GetCurrentProcess(), Branch, 0x10);
        LOGF("TaskScheduler", "minimal: branch restored to %02X %02X", Branch[0], Branch[1]);
    }
}

static bool ArmLoaderBreakpoint()
{
    CONTEXT Ctx = {};
    Ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (!GetThreadContext(GetCurrentThread(), &Ctx))
        return false;
    auto Base = reinterpret_cast<unsigned long long>(GetModuleHandleW(nullptr));
    Ctx.Dr0 = Base + 0x25781D0;
    Ctx.Dr7 |= 1;          // L0 enable, execute
    Ctx.Dr7 &= ~(0xFULL << 16ULL); // RW0 = 00 execute, LEN0 = 0000
    if (!SetThreadContext(GetCurrentThread(), &Ctx))
        return false;
    g_loader_bp_armed = 1;
    return true;
}

static void DisarmLoaderBreakpoint()
{
    g_loader_bp_armed = 0;
    CONTEXT Ctx = {};
    Ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (GetThreadContext(GetCurrentThread(), &Ctx))
    {
        Ctx.Dr0 = 0;
        Ctx.Dr7 = 0;
        SetThreadContext(GetCurrentThread(), &Ctx);
    }
}

static void LogLoaderContext(const char* Tag)
{
    LOGF("TaskScheduler", "minimal: %s captured %d contexts", Tag, g_loader_ctx_count);
    for (int c = 0; c < g_loader_ctx_count; ++c)
    {
        LOGF("TaskScheduler", "minimal: ctx[%d] ptr=0x%llX ret=0x%llX", c, g_loader_ctx_ptrs[c], g_loader_ctx_ret[c]);
        {
            const auto* C = g_loader_ctx[c];
            const auto Src = *reinterpret_cast<const unsigned long long*>(C + 0x30);
            const auto Data = *reinterpret_cast<const unsigned long long*>(C + 0x38);
            const auto Size = *reinterpret_cast<const unsigned long long*>(C + 0x40);
            const auto Env = *reinterpret_cast<const unsigned long long*>(C + 0x48);
            unsigned char Head[16] = {};
            SIZE_T Got = 0;
            if (Data)
                ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(Data), Head, 16, &Got);
            LOGF("TaskScheduler", "minimal: ctx[%d] src=0x%llX data=0x%llX size=%llu env=%llu head=%02X %02X %02X %02X %02X %02X %02X %02X",
                 c, Src, Data, Size, Env, Head[0], Head[1], Head[2], Head[3], Head[4], Head[5], Head[6], Head[7]);
        }
        for (int Off = 0; Off < 0x100; Off += 0x20)
        {
            const auto* Q = reinterpret_cast<const unsigned long long*>(g_loader_ctx[c] + Off);
            LOGF("TaskScheduler", "minimal: ctx[%d]+%03X = %016llX %016llX %016llX %016llX",
                 c, Off, Q[0], Q[1], Q[2], Q[3]);
        }
    }
}

static int LoadDirectPOD(lua_State* L, void* Context)
{
    __try
    {
        using Fn = int(__fastcall*)(lua_State*, void*);
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        return reinterpret_cast<Fn>(Base + 0x25781D0)(L, Context);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: direct deserializer threw 0x%lX rip=0x%llX addr=0x%llX access=%llu rax=0x%llX rcx=0x%llX rdx=0x%llX",
             GetExceptionCode(), g_fault_rip, g_fault_addr, g_fault_access, g_fault_rax, g_fault_rcx, g_fault_rdx);
        g_fault_rip = 0;
        return -1;
    }
}

static int CallResumePOD(lua_State* L, void* Func, int Mode)
{
    __try
    {
        using Fn = int(__fastcall*)(lua_State*, void*, void*, unsigned long long);
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        auto F = reinterpret_cast<Fn>(Base + 0x2554EB0);
        if (Mode == 1)
            return F(L, Func, nullptr, 0);
        return F(L, nullptr, Func, 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: call sweep mode %d threw 0x%lX", Mode, GetExceptionCode());
        return -999;
    }
}

static void LogState(const char* Tag, lua_State* L)
{
    auto Lp = reinterpret_cast<unsigned char*>(L);
    const auto Ci = *reinterpret_cast<unsigned long long*>(Lp + 0x58);
    const auto Base = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
    const auto Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    LOGF("TaskScheduler", "minimal: %s ci=0x%llX base=0x%llX top=0x%llX", Tag, Ci, Base, Top);
}

static int CallVariantPOD(lua_State* L, void* Func, int Mode)
{
    __try
    {
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        if (Mode == 3)
        {
            using Fn = int(__fastcall*)(lua_State*, void*, void*, void*, void*);
            unsigned char TV[3][16] = {};
            return reinterpret_cast<Fn>(Base + 0x256A610)(L, Func, TV[0], TV[1], TV[2]);
        }
        using Fn = int(__fastcall*)(lua_State*, void*, void*, unsigned long long);
        auto F = reinterpret_cast<Fn>(Base + 0x2554EB0);
        if (Mode == 1)
            return F(L, Func, nullptr, 0);
        return F(L, nullptr, Func, 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: call variant %d threw 0x%lX", Mode, GetExceptionCode());
        return -999;
    }
}

static void ManualFrameExec(lua_State* L)
{
    __try
    {
        auto Lp = reinterpret_cast<unsigned char*>(L);
        const auto Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
        const auto FuncSlot = Top - 16;
        const auto Closure = *reinterpret_cast<unsigned long long*>(FuncSlot);
        const auto Proto = Closure ? *reinterpret_cast<unsigned long long*>(Closure + 0x18) : 0;
        const auto Code = Proto ? *reinterpret_cast<unsigned long long*>(Proto + 0x78) : 0;
        const auto K70 = Proto ? *reinterpret_cast<unsigned long long*>(Proto + 0x70) : 0;
        LOGF("TaskScheduler", "minimal: frame func=0x%llX closure=0x%llX proto=0x%llX code78=0x%llX k70=0x%llX", FuncSlot, Closure, Proto, Code, K70);

        const auto Ci0 = *reinterpret_cast<unsigned long long*>(Lp + 0x58);
        const auto NewCi = Ci0 + 0x30;
        // CallInfo: base 0, func 8, top 0x10, Proto* 0x18, savedpc 0x20, nresults 0x28, flags 0x2C
        // Engine CallInfo layout deduced from interpreter prologue and call setup:
        //   +0x00 Proto*, +0x08 func TValue*, +0x10 base, +0x18 top, +0x20 savedpc, +0x2C flags
        *reinterpret_cast<unsigned long long*>(NewCi + 0x00) = Proto;
        *reinterpret_cast<unsigned long long*>(NewCi + 0x08) = FuncSlot;
        *reinterpret_cast<unsigned long long*>(NewCi + 0x10) = Top;
        *reinterpret_cast<unsigned long long*>(NewCi + 0x18) = Top + 16ull * 64ull;
        *reinterpret_cast<unsigned long long*>(NewCi + 0x20) = Code;
        *reinterpret_cast<int*>(NewCi + 0x28) = 0;
        *reinterpret_cast<unsigned int*>(NewCi + 0x2C) = 1; // LUA_CALLINFO_RETURN
        *reinterpret_cast<unsigned long long*>(Lp + 0x58) = NewCi;
        *reinterpret_cast<unsigned long long*>(Lp + 0x78) = Top;
        *reinterpret_cast<unsigned long long*>(Lp + 0x80) = Top;

        using Fn = int(__fastcall*)(lua_State*);
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        g_fault_rip = 0;
        const int Result = reinterpret_cast<Fn>(Base + 0x258E0C0)(L);
        LOGF("TaskScheduler", "minimal: interpreter returned %d", Result);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: manual frame threw 0x%lX rip=0x%llX addr=0x%llX access=%llu rax=0x%llX rcx=0x%llX rdx=0x%llX r15=0x%llX",
             GetExceptionCode(), g_fault_rip, g_fault_addr, g_fault_access, g_fault_rax, g_fault_rcx, g_fault_rdx, g_fault_r15);
        g_fault_rip = 0;
    }
}

static int TaskDeferPOD(lua_State* L, unsigned long long Rva)
{
    __try
    {
        using Fn = int(__fastcall*)(lua_State*);
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        return reinterpret_cast<Fn>(Base + Rva)(L);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: TaskDefer(0x%llX) threw 0x%lX", Rva, GetExceptionCode());
        return -999;
    }
}

static int RunInterpCpp(lua_State* L)
{
    using Fn = int(__fastcall*)(lua_State*);
    auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    try
    {
        return reinterpret_cast<Fn>(Base + 0x259B710)(L);
    }
    catch (const std::exception& Error)
    {
        LOGF("TaskScheduler", "minimal: interpreter lua_exception: %s", Error.what());
        return -1;
    }
    catch (...)
    {
        LOGF("TaskScheduler", "minimal: interpreter unknown C++ exception");
        return -2;
    }
}

static int RunClosureEntry(lua_State* L, void* Ud)
{
    (void)Ud;
    using Fn = int(__fastcall*)(lua_State*);
    auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    return reinterpret_cast<Fn>(Base + 0x259B710)(L);
}

static int ProtectedPOD(lua_State* L, void* Fn, void* Ud)
{
    __try
    {
        using P = int(__fastcall*)(lua_State*, void*, void*);
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        return reinterpret_cast<P>(Base + 0x6D1B80)(L, Fn, Ud);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: protected runner threw 0x%lX", GetExceptionCode());
        return -999;
    }
}

static void SetupFrame(lua_State* L)
{
    auto Lp = reinterpret_cast<unsigned char*>(L);
    const auto Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    const auto FuncSlot = Top - 16;
    const auto Closure = *reinterpret_cast<unsigned long long*>(FuncSlot);
    const auto Proto = Closure ? *reinterpret_cast<unsigned long long*>(Closure + 0x18) : 0;
    const auto Code50 = Proto ? *reinterpret_cast<unsigned long long*>(Proto + 0x50) : 0;
    const auto Code78 = Proto ? *reinterpret_cast<unsigned long long*>(Proto + 0x78) : 0;
    LOGF("TaskScheduler", "minimal: setup frame func=0x%llX closure=0x%llX proto=0x%llX code50=0x%llX code78=0x%llX encdis=%d",
         FuncSlot, Closure, Proto, Code50, Code78, Shared::OpcodeEncodeDisabled ? 1 : 0);
    for (const auto Candidate : { Code50, Code78 })
    {
        if (!Candidate)
            continue;
        unsigned int W[4] = {};
        SIZE_T G = 0;
        ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(Candidate), W, sizeof(W), &G);
        LOGF("TaskScheduler", "minimal: words@0x%llX = %08X %08X %08X %08X", Candidate, W[0], W[1], W[2], W[3]);
        unsigned char B[24] = {};
        SIZE_T GB = 0;
        ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(Candidate), B, sizeof(B), &GB);
        LOGF("TaskScheduler", "minimal: bytes@0x%llX = %02X %02X %02X %02X %02X %02X %02X %02X | %02X %02X %02X %02X %02X %02X %02X %02X | %02X %02X %02X %02X %02X %02X %02X %02X",
             Candidate, B[0],B[1],B[2],B[3],B[4],B[5],B[6],B[7],B[8],B[9],B[10],B[11],B[12],B[13],B[14],B[15],B[16],B[17],B[18],B[19],B[20],B[21],B[22],B[23]);
    }
    const auto Code = Code78;
    if (Closure)
    {
        const auto* C = reinterpret_cast<const unsigned long long*>(Closure);
        LOGF("TaskScheduler", "minimal: closure qwords %016llX %016llX %016llX %016llX %016llX %016llX", C[0], C[1], C[2], C[3], C[4], C[5]);
    }
    if (Proto)
    {
        const auto* P = reinterpret_cast<const unsigned long long*>(Proto);
        for (int Row = 0; Row < 12; ++Row)
            LOGF("TaskScheduler", "minimal: proto+%02X = %016llX %016llX %016llX %016llX",
                 Row * 0x20, P[Row * 4], P[Row * 4 + 1], P[Row * 4 + 2], P[Row * 4 + 3]);
    }
    if (Code)
    {
        unsigned int Insns[4] = {};
        SIZE_T Got = 0;
        ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(Code), Insns, sizeof(Insns), &Got);
        LOGF("TaskScheduler", "minimal: code words %08X %08X %08X %08X", Insns[0], Insns[1], Insns[2], Insns[3]);
    }
    // Engine layout (docs/ENGINE-THROW-SITES.md, docs/PROTO-LAYOUT.md):
    // CallInfo: p@0, func@8, base@0x10, top@0x18, savedpc@0x20, nresults@0x28, flags@0x2C
    // Proto: maxstacksize@0x03, codeentry@0x20, code@0x78, sizecode@0xAC
    const auto CodeEntry = Proto ? *reinterpret_cast<unsigned long long*>(Proto + 0x20) : 0;
    unsigned int MaxStack = 2;
    if (Proto)
        MaxStack = *reinterpret_cast<unsigned char*>(Proto + 0x03);
    if (MaxStack < 2 || MaxStack > 250)
        MaxStack = 2;
    LOGF("TaskScheduler", "minimal: engine frame codeentry=0x%llX maxstack=%u", CodeEntry, MaxStack);
    const auto Ci0 = *reinterpret_cast<unsigned long long*>(Lp + 0x58);
    const auto NewCi = Ci0 + 0x30;
    const auto Base = FuncSlot + 0x10;
    *reinterpret_cast<unsigned long long*>(NewCi + 0x00) = Proto;
    *reinterpret_cast<unsigned long long*>(NewCi + 0x08) = FuncSlot;
    *reinterpret_cast<unsigned long long*>(NewCi + 0x10) = Base;
    *reinterpret_cast<unsigned long long*>(NewCi + 0x18) = Base + 16ull * MaxStack;
    *reinterpret_cast<unsigned long long*>(NewCi + 0x20) = Code;   // value of p->code (+0x78)
    *reinterpret_cast<int*>(NewCi + 0x28) = -1;                    // MULTRET
    *reinterpret_cast<unsigned int*>(NewCi + 0x2C) = 1;            // LUA_CALLINFO_RETURN
    *reinterpret_cast<unsigned long long*>(Lp + 0x58) = NewCi;
    *reinterpret_cast<unsigned long long*>(Lp + 0x78) = Base;      // L->base is read by the interpreter
    *reinterpret_cast<unsigned long long*>(Lp + 0x80) = Base + 16ull * MaxStack;
}

static int CallOpCpp(lua_State* L)
{
    using Fn = int(__fastcall*)(lua_State*, int);
    auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    try
    {
        return reinterpret_cast<Fn>(Base + 0x254D090)(L, 0);
    }
    catch (const std::exception& Error)
    {
        LOGF("TaskScheduler", "minimal: callop lua_exception: %s", Error.what());
        return -1;
    }
    catch (...)
    {
        LOGF("TaskScheduler", "minimal: callop unknown C++ exception");
        return -2;
    }
}

static int CallOpPOD(lua_State* L, int NArgs)
{
    __try
    {
        using Fn = int(__fastcall*)(lua_State*, int);
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        return reinterpret_cast<Fn>(Base + 0x254D090)(L, NArgs);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: call op threw 0x%lX p0=0x%llX p1=0x%llX p2=0x%llX p3=0x%llX",
             GetExceptionCode(), g_fault_p0, g_fault_p1, g_fault_p2, g_fault_p3);
        if (g_fault_p1)
        {
            unsigned char Obj[64] = {};
            SIZE_T Got = 0;
            ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(g_fault_p1), Obj, sizeof(Obj), &Got);
            LOGF("TaskScheduler", "minimal: thrown obj %02X %02X %02X %02X %02X %02X %02X %02X | %02X %02X %02X %02X %02X %02X %02X %02X | %02X %02X %02X %02X %02X %02X %02X %02X | %02X %02X %02X %02X %02X %02X %02X %02X",
                 Obj[0],Obj[1],Obj[2],Obj[3],Obj[4],Obj[5],Obj[6],Obj[7],Obj[8],Obj[9],Obj[10],Obj[11],Obj[12],Obj[13],Obj[14],Obj[15],
                 Obj[16],Obj[17],Obj[18],Obj[19],Obj[20],Obj[21],Obj[22],Obj[23],Obj[24],Obj[25],Obj[26],Obj[27],Obj[28],Obj[29],Obj[30],Obj[31]);
        }
        if (g_fault_p2)
        {
            unsigned long long NamePtr = 0;
            SIZE_T Got = 0;
            if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(g_fault_p2 + 8), &NamePtr, sizeof(NamePtr), &Got) && NamePtr)
            {
                char Name[160] = {};
                ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(NamePtr), Name, sizeof(Name) - 1, &Got);
                LOGF("TaskScheduler", "minimal: thrown type name: %s", Name);
            }
        }
        return -999;
    }
}

static unsigned long long g_proto_caps = 0x803FFFFFFFFFFF00ull;

static void StampProtoCapsRecursive(unsigned long long Proto, int Depth)
{
    if (!Proto || Depth > 8)
        return;
    __try
    {
        *reinterpret_cast<unsigned long long*>(Proto + 0x28) =
            reinterpret_cast<unsigned long long>(&g_proto_caps) - (Proto + 0x28);
        const unsigned long long PField = Proto + 0x50;
        const unsigned long long Children = *reinterpret_cast<unsigned long long*>(PField) - PField;
        const int SizeP = *reinterpret_cast<int*>(Proto + 0xBC);
        if (Children && SizeP > 0 && SizeP < 1024)
        {
            for (int I = 0; I < SizeP; ++I)
            {
                const auto Child = *reinterpret_cast<unsigned long long*>(Children + 8ull * I);
                StampProtoCapsRecursive(Child, Depth + 1);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

static void StampCapabilitiesPOD(lua_State* L)
{
    __try
    {
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        const auto Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
        if (Top < 16)
            return;
        const auto Closure = *reinterpret_cast<unsigned long long*>(Top - 16);
        const auto Proto = Closure ? *reinterpret_cast<unsigned long long*>(Closure + 0x18) : 0;
        if (Proto)
            StampProtoCapsRecursive(Proto, 0);
        const auto Ctx = *reinterpret_cast<unsigned long long*>(Lp + 0x48);
        unsigned long long Base = 0;
        if (Ctx)
        {
            const auto BasePtr = Ctx + 0x48;
            Base = *reinterpret_cast<unsigned long long*>(BasePtr);
            const unsigned long long Needed = 0x100000ull | 0x400000000ull;
            if ((Base & Needed) != Needed)
            {
                Base |= Needed;
                *reinterpret_cast<unsigned long long*>(BasePtr) = Base;
            }
        }
        LOGF("TaskScheduler", "engine: stamped proto caps proto=0x%llX ctx=0x%llX base=0x%llX",
             Proto, Ctx, Base);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: StampCapabilities threw 0x%lX", GetExceptionCode());
    }
}

static int WrapperPOD(lua_State* L, void* Container, const char* Source);
static void PatchBytecodeAuth();

struct EngineThreadCall
{
    lua_State* L;
    void* Func;
    int NResults;
};

static int __fastcall EngineThreadThunk(void* Ud)
{
    auto* C = static_cast<EngineThreadCall*>(Ud);
    using LuaDCallFn = int(__fastcall*)(lua_State*, void*, int);
    auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    return reinterpret_cast<LuaDCallFn>(Base + 0x254D090)(C->L, C->Func, C->NResults);
}

static lua_State* FindScriptParent(lua_State* Main)
{
    unsigned long long Found = 0;
    __try
    {
        Main = Main;
        unsigned char* Mp = reinterpret_cast<unsigned char*>(Main);
        unsigned long long Global = *reinterpret_cast<unsigned long long*>(Mp + 0x68);
        unsigned long long Node = Global ? *reinterpret_cast<unsigned long long*>(Global + 0x50) : 0;
        for (int I = 0; I < 256 && Node; ++I)
        {
            unsigned char* Np = reinterpret_cast<unsigned char*>(Node);
            unsigned long long Next = *reinterpret_cast<unsigned long long*>(Np + 0x08);
            unsigned long long NodeCtx = *reinterpret_cast<unsigned long long*>(Np + 0x48);
            unsigned long long NodeStack = *reinterpret_cast<unsigned long long*>(Np + 0x70);
            unsigned long long NodeTop = *reinterpret_cast<unsigned long long*>(Np + 0x80);
            if (NodeCtx && NodeStack && NodeTop > NodeStack && (NodeTop - NodeStack) < 0x100000ull && Np[6] == 1)
            {
                Found = Node;
                break;
            }
            Node = Next;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Found = 0;
    }
    if (Found)
        LOGF("TaskScheduler", "engine-thread: dormant script parent=0x%llX", Found);
    return reinterpret_cast<lua_State*>(Found);
}

static lua_State* FindScriptParentOld(lua_State* Main)
{
    if (!Main)
        return nullptr;
    auto* Mp = reinterpret_cast<unsigned char*>(Main);
    unsigned long long Global = *reinterpret_cast<unsigned long long*>(Mp + 0x68);
    if (!Global)
        return nullptr;
    unsigned long long Node = *reinterpret_cast<unsigned long long*>(Global + 0x50);
    for (int I = 0; I < 256 && Node; ++I)
    {
        auto* Np = reinterpret_cast<unsigned char*>(Node);
        unsigned long long Next = *reinterpret_cast<unsigned long long*>(Np + 0x08);
        unsigned long long NodeCtx = *reinterpret_cast<unsigned long long*>(Np + 0x48);
        unsigned long long NodeStack = *reinterpret_cast<unsigned long long*>(Np + 0x70);
        unsigned long long NodeTop = *reinterpret_cast<unsigned long long*>(Np + 0x80);
        if (NodeCtx && NodeStack && NodeTop > NodeStack && (NodeTop - NodeStack) < 0x100000ull && Np[6] == 1)
        {
            LOGF("TaskScheduler", "engine-thread: dormant script parent=0x%llX ctx=0x%llX status=%u", Node, NodeCtx, Np[6]);
            return reinterpret_cast<lua_State*>(Node);
        }
        Node = Next;
    }
    return nullptr;
}

static bool RunOnEngineThread(lua_State* Parent, const std::string& Source)
{
    if (!Parent)
        return false;
    auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    using CreateThreadFn = void*(__fastcall*)(void*, lua_State*);
    using RawRunProtectedFn = int(__fastcall*)(lua_State*, int(__fastcall*)(void*), void*);
    unsigned long long Handle[2] = { 0, 0 };
    if (!reinterpret_cast<CreateThreadFn>(Base + 0x41D73E0)(Handle, Parent) || !Handle[0])
    {
        LOGF("TaskScheduler", "engine-thread: factory failed");
        return false;
    }
    auto L2 = *reinterpret_cast<lua_State**>(reinterpret_cast<unsigned char*>(Handle[0]) + 0x28);
    if (!L2)
    {
        LOGF("TaskScheduler", "engine-thread: null state");
        return false;
    }
    auto* Lp = reinterpret_cast<unsigned char*>(L2);
    const auto Ctx = *reinterpret_cast<unsigned long long*>(Lp + 0x48);
    if (!Ctx)
    {
        LOGF("TaskScheduler", "engine-thread: factory left no security context");
        return false;
    }
    auto* Mask = reinterpret_cast<unsigned long long*>(Ctx + 0x48);
    *Mask = ~0ull;
    *reinterpret_cast<unsigned int*>(Ctx + 0x30) = 2;
    unsigned long long ChainA = *reinterpret_cast<unsigned long long*>(Ctx + 0x18);
    unsigned long long ChainB = ChainA ? *reinterpret_cast<unsigned long long*>(ChainA + 0x08) : 0;
    unsigned long long ChainG = ChainB ? *reinterpret_cast<unsigned long long*>(ChainB + 0x100) : 0;
    if (ChainG)
        *reinterpret_cast<unsigned char*>(ChainG + 0x55D) = 0;
    *reinterpret_cast<unsigned long long*>(Base + 0x8128820) = 0;
    LOGF("TaskScheduler", "engine-thread: L2=0x%llX ownCtx=0x%llX basemask=0x%llX chainA=0x%llX B=0x%llX G=0x%llX",
         L2, Ctx, *Mask, ChainA, ChainB, ChainG);

    PatchBytecodeAuth();
    static const unsigned char kMagic[8] = { 0x52, 0x7A, 0x10, 0x4A, 0x5B, 0x32, 0x09, 0xE0 };
    std::string Container;
    Container.assign(reinterpret_cast<const char*>(kMagic), 8);
    Container += Execution::CompileScript(Source);
    struct BlobPair { const char* Data; unsigned long long Size; } Blob{ Container.data(), Container.size() };
    const int LoadStatus = WrapperPOD(L2, static_cast<void*>(&Blob), "=engine");
    if (LoadStatus != LUA_OK)
    {
        const auto T = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
        if (T >= 16)
        {
            const unsigned int ET = *reinterpret_cast<unsigned int*>(T - 4);
            LOGF("TaskScheduler", "engine-thread: load status=%d top type=%u", LoadStatus, ET);
            if (ET == 5)
            {
                const auto S = *reinterpret_cast<unsigned long long*>(T - 16);
                if (S)
                {
                    const auto Len = *reinterpret_cast<unsigned int*>(S + 0x14);
                    const auto Data = reinterpret_cast<const char*>(S + 0x18);
                    if (Len < 300)
                        LOGF("TaskScheduler", "engine-thread: load error: %.*s", static_cast<int>(Len), Data);
                }
            }
        }
        else
        {
            LOGF("TaskScheduler", "engine-thread: load status=%d top empty", LoadStatus);
        }
        return false;
    }
    const auto Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    const auto FuncSlot = Top - 16;
    const auto Closure = *reinterpret_cast<unsigned long long*>(FuncSlot);
    const auto Proto = Closure ? *reinterpret_cast<unsigned long long*>(Closure + 0x18) : 0;
    if (Proto)
        StampProtoCapsRecursive(Proto, 0);
    LOGF("TaskScheduler", "engine-thread: closure=0x%llX proto=0x%llX tag=%u",
         Closure, Proto, *reinterpret_cast<unsigned int*>(FuncSlot + 0x0C));
    if (Proto)
    {
        const auto Field = Proto + 0x28;
        const auto Stored = *reinterpret_cast<unsigned long long*>(Field);
        LOGF("TaskScheduler", "engine-thread: provider field=0x%llX stored=0x%llX decoded=0x%llX gmask=0x%llX",
             Field, Stored, Field + Stored, g_proto_caps);
    }
    Lp[3] = 127;
    using LuaDCallFn = int(__fastcall*)(lua_State*, int);
    int Status = -1;
    try
    {
        if (EngineUseResume)
        {
            unsigned char* Stack = *reinterpret_cast<unsigned char**>(Lp + 0x70);
            unsigned char* BaseCi = *reinterpret_cast<unsigned char**>(Lp + 0x20);
            if (Stack && BaseCi)
            {
                memcpy(Stack, reinterpret_cast<void*>(Top - 16), 16);
                unsigned int MaxStack = Proto ? *reinterpret_cast<unsigned char*>(Proto + 0x03) : 2;
                if (MaxStack < 2 || MaxStack > 250)
                    MaxStack = 2;
                *reinterpret_cast<unsigned long long*>(BaseCi + 0x00) = Proto;
                *reinterpret_cast<unsigned long long*>(BaseCi + 0x08) = reinterpret_cast<unsigned long long>(Stack);
                *reinterpret_cast<unsigned long long*>(BaseCi + 0x10) = reinterpret_cast<unsigned long long>(Stack + 0x10);
                *reinterpret_cast<unsigned long long*>(BaseCi + 0x18) = reinterpret_cast<unsigned long long>(Stack + 0x10 + 16ull * MaxStack);
                if (Proto)
                    *reinterpret_cast<unsigned long long*>(BaseCi + 0x20) = *reinterpret_cast<unsigned long long*>(Proto + 0x78);
                *reinterpret_cast<int*>(BaseCi + 0x28) = -1;
                *reinterpret_cast<unsigned int*>(BaseCi + 0x2C) = 1;
                *reinterpret_cast<unsigned long long*>(Lp + 0x58) = reinterpret_cast<unsigned long long>(BaseCi);
                *reinterpret_cast<unsigned long long*>(Lp + 0x78) = reinterpret_cast<unsigned long long>(Stack + 0x10);
                *reinterpret_cast<unsigned long long*>(Lp + 0x80) = reinterpret_cast<unsigned long long>(Stack + 0x10);
                Lp[3] = 1; // status = LUA_YIELD so lua_resume accepts the thread
                using ResumeFn = int(__fastcall*)(lua_State*, lua_State*, int);
                Status = reinterpret_cast<ResumeFn>(Base + 0x25577C0)(L2, nullptr, 0);
                LOGF("TaskScheduler", "engine-thread: resume status=%d", Status);
            }
        }
        else
        {
            Status = reinterpret_cast<LuaDCallFn>(Base + 0x254D090)(L2, 0);
        }
    }
    catch (const std::exception& Error)
    {
        LOGF("TaskScheduler", "engine-thread: lua_exception: %s", Error.what());
        Status = -1;
    }
    catch (...)
    {
        LOGF("TaskScheduler", "engine-thread: unknown C++ exception");
        Status = -2;
    }
    LOGF("TaskScheduler", "engine-thread: run status=%d top=0x%llX", Status,
         *reinterpret_cast<unsigned long long*>(Lp + 0x80));
    const auto TopNow = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    if (TopNow >= 16)
    {
        const unsigned int ET = *reinterpret_cast<unsigned int*>(TopNow - 4);
        LOGF("TaskScheduler", "engine-thread: post-run top type=%u", ET);
        if (ET == 5 || ET == 7)
        {
            const auto S = *reinterpret_cast<unsigned long long*>(TopNow - 16);
            if (S)
            {
                const auto Len = *reinterpret_cast<unsigned int*>(S + 0x14);
                const auto Data = reinterpret_cast<const char*>(S + 0x18);
                if (Len > 0 && Len < 400)
                    LOGF("TaskScheduler", "engine-thread: post-run msg: %.*s", static_cast<int>(Len), Data);
            }
        }
    }
    return Status == 0;
}

static lua_State* FindLiveScriptThread(lua_State* Main)
{
    unsigned long long Found = 0;
    __try
    {
        unsigned char* Mp = reinterpret_cast<unsigned char*>(Main);
        unsigned long long Global = *reinterpret_cast<unsigned long long*>(Mp + 0x68);
        unsigned long long Node = Global ? *reinterpret_cast<unsigned long long*>(Global + 0x50) : 0;
        for (int I = 0; I < 256 && Node; ++I)
        {
            unsigned char* Np = reinterpret_cast<unsigned char*>(Node);
            unsigned long long Next = *reinterpret_cast<unsigned long long*>(Np + 0x08);
            unsigned long long NodeCtx = *reinterpret_cast<unsigned long long*>(Np + 0x48);
            unsigned long long NodeStack = *reinterpret_cast<unsigned long long*>(Np + 0x70);
            unsigned long long NodeTop = *reinterpret_cast<unsigned long long*>(Np + 0x80);
            if (NodeCtx && NodeStack && NodeTop > NodeStack && (NodeTop - NodeStack) < 0x100000ull && Np[6] != 0)
            {
                Found = Node;
                break;
            }
            Node = Next;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Found = 0;
    }
    return reinterpret_cast<lua_State*>(Found);
}

static bool RunOnScriptThread(lua_State* Main, const std::string& Source)
{
    auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    lua_State* L = FindLiveScriptThread(Main);
    if (!L)
    {
        LOGF("TaskScheduler", "engine-script: no live script thread");
        return false;
    }
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    const auto SavedTop = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    const auto SavedBase = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
    const auto SavedCi = *reinterpret_cast<unsigned long long*>(Lp + 0x58);
    const auto SavedStatus = Lp[3];
    LOGF("TaskScheduler", "engine-script: L=0x%llX status=%u", L, static_cast<unsigned>(Lp[6]));
    PatchBytecodeAuth();
    static const unsigned char kMagic[8] = { 0x52, 0x7A, 0x10, 0x4A, 0x5B, 0x32, 0x09, 0xE0 };
    std::string Container;
    Container.assign(reinterpret_cast<const char*>(kMagic), 8);
    Container += Execution::CompileScript(Source);
    struct BlobPair { const char* Data; unsigned long long Size; } Blob{ Container.data(), Container.size() };
    if (WrapperPOD(L, static_cast<void*>(&Blob), "=script") != LUA_OK)
    {
        LOGF("TaskScheduler", "engine-script: load failed");
        return false;
    }
    const auto Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    const auto Closure = *reinterpret_cast<unsigned long long*>(Top - 16);
    const auto Proto = Closure ? *reinterpret_cast<unsigned long long*>(Closure + 0x18) : 0;
    if (Proto)
        StampProtoCapsRecursive(Proto, 0);
    Lp[3] = 127;
    using LuaDCallFn = int(__fastcall*)(lua_State*, int);
    int Status = -1;
    try
    {
        Status = reinterpret_cast<LuaDCallFn>(Base + 0x254D090)(L, 0);
    }
    catch (const std::exception& Error)
    {
        LOGF("TaskScheduler", "engine-script: lua_exception: %s", Error.what());
    }
    catch (...)
    {
        LOGF("TaskScheduler", "engine-script: unknown C++ exception");
    }
    *reinterpret_cast<unsigned long long*>(Lp + 0x58) = SavedCi;
    *reinterpret_cast<unsigned long long*>(Lp + 0x78) = SavedBase;
    *reinterpret_cast<unsigned long long*>(Lp + 0x80) = SavedTop;
    Lp[3] = SavedStatus;
    LOGF("TaskScheduler", "engine-script: run status=%d", Status);
    return Status == -1;
}

static int CallOpEntry(lua_State* L, void* Ud)
{
    (void)Ud;
    return CallOpPOD(L, 0);
}

static void EngineCall(lua_State* L)
{
    const auto Top = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80);
    if (Top < 16)
    {
        LOGF("TaskScheduler", "minimal: empty stack after load");
        return;
    }
    const auto Type = *reinterpret_cast<unsigned int*>(Top - 4);
    const auto Value = *reinterpret_cast<unsigned long long*>(Top - 16);
    LOGF("TaskScheduler", "minimal: post-load top type=%u value=0x%llX", Type, Value);
    if (Type == 7)
    {
        (void)Top;
        if (EngineCapabilityStamp)
            StampCapabilitiesPOD(L);
        if (EngineUseDefer)
        {
            auto* Lp = reinterpret_cast<unsigned char*>(L);
            const auto SavedTop2 = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
            const auto SavedBase2 = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
            const auto FuncSlot = SavedTop2 - 16;
            *reinterpret_cast<unsigned long long*>(Lp + 0x78) = FuncSlot;
            *reinterpret_cast<unsigned long long*>(Lp + 0x80) = SavedTop2;
            const int Deferred = TaskDeferPOD(L, 0x4305390);
            *reinterpret_cast<unsigned long long*>(Lp + 0x78) = SavedBase2;
            *reinterpret_cast<unsigned long long*>(Lp + 0x80) = SavedTop2;
            LOGF("TaskScheduler", "engine: TaskDefer returned %d", Deferred);
            return;
        }
        LogState("before", L);
        if (Shared::UseCallOp)
        {
            static const bool Direct = std::filesystem::exists(
                std::filesystem::path([]() {
                    char P[MAX_PATH] = {};
                    HMODULE Self = nullptr;
                    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       reinterpret_cast<LPCSTR>(&EngineCall), &Self);
                    GetModuleFileNameA(Self, P, MAX_PATH);
                    std::string Full(P);
                    return Full.substr(0, Full.find_last_of("\\"));
                }()) / "callopdirect.txt");
            if (Direct)
            {
                const int DirectStatus = CallOpCpp(L);
                LOGF("TaskScheduler", "minimal: callop direct status=%d", DirectStatus);
                LogState("after-callop-direct", L);
                return;
            }
            const int Status = ProtectedPOD(L, reinterpret_cast<void*>(&CallOpEntry), nullptr);
            LOGF("TaskScheduler", "minimal: callop protected status=%d", Status);
            const auto TopAfter = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80);
            if (TopAfter >= 16)
            {
                const unsigned int ErrType = *reinterpret_cast<unsigned int*>(TopAfter - 4);
                LOGF("TaskScheduler", "minimal: callop top type=%u", ErrType);
                if (ErrType == 5)
                {
                    const auto Str = *reinterpret_cast<unsigned long long*>(TopAfter - 16);
                    if (Str)
                    {
                        const auto Len = *reinterpret_cast<unsigned int*>(Str + 0x14);
                        const auto Data = reinterpret_cast<const char*>(Str + 0x18);
                        if (Len < 300)
                            LOGF("TaskScheduler", "minimal: callop error: %.*s", static_cast<int>(Len), Data);
                    }
                }
            }
            LogState("after-callop", L);
            return;
        }
        {
            const auto SavedTop = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80);
            const auto SavedBase = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x78);
            const auto SavedCi = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x58);
            reinterpret_cast<unsigned char*>(L)[3] = 127;
            const int Status = CallOpCpp(L);
            *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x58) = SavedCi;
            *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x78) = SavedBase;
            *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) = SavedTop;
            LOGF("TaskScheduler", "minimal: interpreter direct status=%d", Status);
            LogState("after-interp", L);
            if (Status != 0)
            {
                const int D1 = TaskDeferPOD(L, 0x4305390);
                LOGF("TaskScheduler", "minimal: TaskDefer(0x4305390) returned %d", D1);
            }
        }
    }
}

static int WrapperPOD(lua_State* L, void* Container, const char* Source)
{
    __try
    {
        using LoadFn = int(__fastcall*)(lua_State*, void*, const char*, int);
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        return reinterpret_cast<LoadFn>(Base + 0x4123AB0)(L, Container, Source, 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: wrapper threw 0x%lX rip=0x%llX addr=0x%llX access=%llu rax=0x%llX rcx=0x%llX rdx=0x%llX",
             GetExceptionCode(), g_fault_rip, g_fault_addr, g_fault_access, g_fault_rax, g_fault_rcx, g_fault_rdx);
        g_fault_rip = 0;
        return -1;
    }
}

static int AuthProbePOD(lua_State* L, void* Source, void* Data, size_t Size)
{
    __try
    {
        using Fn = int(__fastcall*)(lua_State*, void*, void*, size_t, int);
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        return reinterpret_cast<Fn>(Base + 0x41CDD50)(L, Source, Data, Size, 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: auth probe threw 0x%lX", GetExceptionCode());
        return -999;
    }
}

static bool LoadDirect(lua_State* L, std::string& Bytecode)
{
    PatchBytecodeAuth();
    static bool Captured = false;
    static const unsigned char kMagic2[8] = { 0x52, 0x7A, 0x10, 0x4A, 0x5B, 0x32, 0x09, 0xE0 };
    if (!Captured)
    {
        Captured = true;
        std::string Container;
        Container.assign(reinterpret_cast<const char*>(kMagic2), 8);
        Container += Bytecode;
        {
            auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
            const auto RuntimeMagic = *reinterpret_cast<const unsigned long long*>(Base + 0x6A353A0);
            const auto OurMagic = *reinterpret_cast<const unsigned long long*>(Container.data());
            LOGF("TaskScheduler", "minimal: wrapper args container=0x%llX size=%zu source=0x%llX",
                 reinterpret_cast<unsigned long long>(Container.data()), Container.size(),
                 reinterpret_cast<unsigned long long>("=minimal"));
            LOGF("TaskScheduler", "minimal: magic runtime=0x%016llX ours=0x%016llX match=%d",
                 RuntimeMagic, OurMagic, RuntimeMagic == OurMagic);
        }
        // The wrapper reads a plain {data, size} pair at the bytecode argument, not an MSVC
        // std::string (whose size lives at +0x10). Pass the pair explicitly.
        struct WrapperBlob { const char* Data; unsigned long long Size; };
        WrapperBlob Blob{ Container.data(), static_cast<unsigned long long>(Container.size()) };
        for (int Try = 0; Try < 4 && g_loader_ctx_count < 8; ++Try)
        {
            if (!ArmLoaderBreakpoint())
                break;
            const int WStatus = WrapperPOD(L, static_cast<void*>(&Blob), "=minimal");
            DisarmLoaderBreakpoint();
            LOGF("TaskScheduler", "minimal: wrapper status=%d try=%d", WStatus, Try);
        }
        LogLoaderContext("wrapper");
    }

    auto Lp = reinterpret_cast<unsigned char*>(L);
    const auto Top0 = *reinterpret_cast<unsigned long long*>(Lp + 0x80);

    for (int Attempt = 1; Attempt <= 1; ++Attempt)
    {
        unsigned char Context[128] = {};
        const char* Name = "=minimal";
        *reinterpret_cast<const char**>(Context + 48) = Name;
        *reinterpret_cast<unsigned char**>(Context + 56) = reinterpret_cast<unsigned char*>(Bytecode.data());
        *reinterpret_cast<size_t*>(Context + 64) = Bytecode.size();
        *reinterpret_cast<int*>(Context + 72) = 0;

        *reinterpret_cast<unsigned long long*>(Lp + 0x80) = Top0;
        LoadDirectPOD(L, Context);
        const auto Top1 = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
        if (Top1 == Top0 + 16)
        {
            const auto Type = *reinterpret_cast<unsigned int*>(Top1 - 4);
            const auto Value = *reinterpret_cast<unsigned long long*>(Top1 - 16);
            LOGF("TaskScheduler", "minimal: attempt %d closure candidate type=%u value=0x%llX", Attempt, Type, Value);
            if (Type == 7 && Value != 0)
                return true;
        }
        LOGF("TaskScheduler", "minimal: attempt %d no closure (top=0x%llX)", Attempt, Top1);
        *reinterpret_cast<unsigned long long*>(Lp + 0x80) = Top0;
    }
    LOGF("TaskScheduler", "minimal: all load attempts failed");
    return false;
}

static bool EngineLoadRaw(lua_State* L, std::string& Bytecode)
{
    PatchBytecodeAuth();
    // The engine loader (sub_7FF65C2A3AB0) only treats the buffer as bytecode when it starts
    // with this 8-byte build signature (qword_7FF65EBB53A0); otherwise it compiles it as source.
    static const unsigned char kBytecodeMagic[8] = { 0x52, 0x7A, 0x10, 0x4A, 0x5B, 0x32, 0x09, 0xE0 };
    std::string Container;
    Container.assign(reinterpret_cast<const char*>(kBytecodeMagic), 8);
    Container += Bytecode;

    std::string Source;
    const int Status = LoadRawPOD(L, static_cast<void*>(&Container), static_cast<void*>(&Source));
    LOGF("TaskScheduler", "minimal: engine load status=%d", Status);
    if (Status != LUA_OK)
    {
        LOGF("TaskScheduler", "minimal: load failed (buffer %zu bytes)", Container.size());
        {
            char Hex[3 * 24 + 1] = {};
            const size_t N = Container.size() > 24 ? 24 : Container.size();
            for (size_t i = 0; i < N; ++i)
                std::snprintf(Hex + i * 3, 4, "%02X ", static_cast<unsigned char>(Container[i]));
            LOGF("TaskScheduler", "minimal: buffer head: %s", Hex);
        }
        DumpLoadError(L);
        lua_pop(L, 1);
        return false;
    }
    return true;
}

static void PcallRaw(lua_State* L)
{
    __try
    {
        // Unprotected call on the success path: avoids global->errorjmp entirely,
        // which is the remaining unverified field in global_State.
        lua_call(L, 0, 0);
        LOGF("TaskScheduler", "minimal: lua_call returned");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: pcall threw 0x%lX", GetExceptionCode());
    }
}

static bool RunDirectScript(lua_State* L, std::string Script)
{
    if (!L || Script.empty())
        return false;
    std::string Bytecode = Execution::CompileScript(Script);
    LOGF("TaskScheduler", "minimal: compiled %zu bytes", Bytecode.size());
    if (!LoadDirect(L, Bytecode))
        return false;
    EngineCall(L);
    return true;
}

static int OurLoadPOD(lua_State* L, const char* Name, const char* Data, size_t Size)
{
    __try
    {
        return luau_load(L, Name, Data, Size, 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: our luau_load threw 0x%lX", GetExceptionCode());
        return -999;
    }
}

static void OurCallPOD(lua_State* L)
{
    __try
    {
        lua_call(L, 0, 0);
        LOGF("TaskScheduler", "minimal: our lua_call returned");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: our lua_call threw 0x%lX", GetExceptionCode());
    }
}

typedef void* (*IsoCreate_t)();
typedef void (*IsoSetPrint_t)(void*, void (*)(const char*, int));
typedef void (*IsoInit_t)(void*);
typedef int (*IsoRun_t)(void*, const char*);
static void* g_IsoState = nullptr;
static unsigned long long g_RealScriptContext = 0;
static IsoRun_t g_IsoRun = nullptr;

static void IsoPrintBridge(const char* Text, int Length)
{
    const int N = Length < 0 ? static_cast<int>(std::strlen(Text)) : Length;
    LOGF("TaskScheduler", "print: %.*s", N, Text);
    __try
    {
        Roblox::Print(0, "%.*s", N, Text);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "print: engine Print threw 0x%lX", GetExceptionCode());
    }
}

static void ProbePrintLevelsPOD()
{
    __try
    {
        for (int Level : { 0, 1, 2, 3, 4, 6 })
        {
            Roblox::Print(Level, "LEVELTEST_%d", Level);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "print: level probe threw 0x%lX", GetExceptionCode());
    }
}

static bool ProbeReadable(unsigned long long Address, size_t Size)
{
    if (!Address || Address < 0x10000 || Address > 0x7FFFFFFFFFFFull)
        return false;
    MEMORY_BASIC_INFORMATION Info{};
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(Address), &Info, sizeof(Info)))
        return false;
    if (Info.State != MEM_COMMIT || (Info.Protect & PAGE_GUARD))
        return false;
    const unsigned long long End = Address + Size;
    const unsigned long long RegionEnd = reinterpret_cast<unsigned long long>(Info.BaseAddress) + Info.RegionSize;
    return End <= RegionEnd;
}

static void ProbeClassNamePOD(unsigned long long Instance, char* Out, size_t Cap)
{
    if (Out && Cap)
        Out[0] = 0;
    __try
    {
        if (!ProbeReadable(Instance, 0x20))
            return;
        const auto Descriptor = *reinterpret_cast<unsigned long long*>(Instance + 0x18);
        if (!ProbeReadable(Descriptor + 0x8, 8))
            return;
        const auto NamePtr = *reinterpret_cast<unsigned long long*>(Descriptor + 0x8);
        if (!ProbeReadable(NamePtr, 2))
            return;
        const char* C = reinterpret_cast<const char*>(NamePtr);
        size_t I = 0;
        for (; I + 1 < Cap && C[I]; ++I)
            Out[I] = C[I];
        Out[I] = 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        if (Out && Cap)
            Out[0] = 0;
    }
}

static void ProbeInstanceNamePOD(unsigned long long Instance, char* Out, size_t Cap)
{
    if (Out && Cap)
        Out[0] = 0;
    __try
    {
        if (!ProbeReadable(Instance + 0x68, 8))
            return;
        const auto Str = *reinterpret_cast<unsigned long long*>(Instance + 0x68);
        if (!ProbeReadable(Str, 0x20))
            return;
        const auto Size = *reinterpret_cast<unsigned long long*>(Str + 0x10);
        const auto Cap2 = *reinterpret_cast<unsigned long long*>(Str + 0x18);
        if (Size > 256)
            return;
        const unsigned long long Data = (Cap2 <= 15) ? Str : *reinterpret_cast<unsigned long long*>(Str);
        if (!ProbeReadable(Data, static_cast<size_t>(Size) + 1))
            return;
        const char* C = reinterpret_cast<const char*>(Data);
        size_t I = 0;
        for (; I + 1 < Cap && I < Size; ++I)
            Out[I] = C[I];
        Out[I] = 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        if (Out && Cap)
            Out[0] = 0;
    }
}

static unsigned long long ProbeChildCount(unsigned long long Instance)
{
    __try
    {
        if (!ProbeReadable(Instance + 0x70, 8))
            return 0;
        const auto Container = *reinterpret_cast<unsigned long long*>(Instance + 0x70);
        if (!ProbeReadable(Container, 16))
            return 0;
        const auto Begin = *reinterpret_cast<unsigned long long*>(Container);
        const auto End = *reinterpret_cast<unsigned long long*>(Container + 8);
        if (End <= Begin || End - Begin > 16 * 4096)
            return 0;
        return (End - Begin) / 16;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static unsigned long long ProbeChildAt(unsigned long long Instance, unsigned long long Index)
{
    __try
    {
        if (!ProbeReadable(Instance + 0x70, 8))
            return 0;
        const auto Container = *reinterpret_cast<unsigned long long*>(Instance + 0x70);
        if (!ProbeReadable(Container, 16))
            return 0;
        const auto Begin = *reinterpret_cast<unsigned long long*>(Container);
        const auto Slot = Begin + Index * 16;
        if (!ProbeReadable(Slot, 16))
            return 0;
        return *reinterpret_cast<unsigned long long*>(Slot);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static void RealTreeProbe()
{
    char ClassBuf[64] = {};
    char NameBuf[128] = {};
    __try
    {
        const auto FakeDataModel = *reinterpret_cast<unsigned long long*>(Offsets::DataModel::FakeDataModelPointer);
        const auto DataModel = task_scheduler::GetDataModel();
        ProbeClassNamePOD(DataModel, ClassBuf, sizeof(ClassBuf));
        LOGF("TaskScheduler", "realtree: fake=0x%llX datamodel=0x%llX class=%s",
             FakeDataModel, DataModel, ClassBuf);
        if (!DataModel)
            return;
        const auto Workspace = *reinterpret_cast<unsigned long long*>(DataModel + 0x168);
        ProbeClassNamePOD(Workspace, ClassBuf, sizeof(ClassBuf));
        ProbeInstanceNamePOD(Workspace, NameBuf, sizeof(NameBuf));
        LOGF("TaskScheduler", "realtree: workspace=0x%llX class=%s name=%s children=%llu",
             Workspace, ClassBuf, NameBuf, ProbeChildCount(Workspace));
        const unsigned long long ChildCount = ProbeChildCount(Workspace);
        for (unsigned long long I = 0; I < ChildCount && I < 10; ++I)
        {
            const auto Child = ProbeChildAt(Workspace, I);
            ProbeClassNamePOD(Child, ClassBuf, sizeof(ClassBuf));
            ProbeInstanceNamePOD(Child, NameBuf, sizeof(NameBuf));
            LOGF("TaskScheduler", "realtree: workspace[%llu] = 0x%llX %s '%s'", I, Child, ClassBuf, NameBuf);
        }
        const auto Begin = *reinterpret_cast<unsigned long long*>(DataModel + 0x98);
        const auto End = *reinterpret_cast<unsigned long long*>(DataModel + 0xA0);
        if (Begin && End > Begin && (End - Begin) <= 16 * 4096)
        {
            const unsigned long long Count = (End - Begin) / 16;
            LOGF("TaskScheduler", "realtree: services count=%llu", Count);
            for (unsigned long long I = 0; I < Count && I < 12; ++I)
            {
                const auto Slot = Begin + I * 16;
                if (!ProbeReadable(Slot, 16))
                    break;
                const auto Service = *reinterpret_cast<unsigned long long*>(Slot);
                ProbeClassNamePOD(Service, ClassBuf, sizeof(ClassBuf));
                ProbeInstanceNamePOD(Service, NameBuf, sizeof(NameBuf));
                LOGF("TaskScheduler", "realtree: service[%llu] = 0x%llX %s '%s'", I, Service, ClassBuf, NameBuf);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "realtree: probe threw 0x%lX", GetExceptionCode());
    }
}

static bool TryIsolatedVm(lua_State* MainThread)
{
    char ModulePath[MAX_PATH] = {};
    HMODULE Self = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCSTR>(&TryIsolatedVm), &Self) || !Self)
        return false;
    GetModuleFileNameA(Self, ModulePath, MAX_PATH);
    const std::filesystem::path Dir = std::filesystem::path(ModulePath).parent_path();
    if (!std::filesystem::exists(Dir / "isovm.txt"))
        return false;

    RealTreeProbe();
    const std::filesystem::path DllPath = Dir / "IsoVM.dll";
    HMODULE Dll = LoadLibraryW(DllPath.wstring().c_str());
    if (!Dll)
    {
        LOGF("TaskScheduler", "isovm: LoadLibrary failed %lu", GetLastError());
        return false;
    }
    auto Create = reinterpret_cast<IsoCreate_t>(GetProcAddress(Dll, "IsoCreate"));
    auto SetPrint = reinterpret_cast<IsoSetPrint_t>(GetProcAddress(Dll, "IsoSetPrint"));
    auto Init = reinterpret_cast<IsoInit_t>(GetProcAddress(Dll, "IsoInit"));
    auto Run = reinterpret_cast<IsoRun_t>(GetProcAddress(Dll, "IsoRun"));
    if (!Create || !SetPrint || !Run)
    {
        LOGF("TaskScheduler", "isovm: missing exports");
        return false;
    }
    void* State = Create();
    if (!State)
    {
        LOGF("TaskScheduler", "isovm: IsoCreate failed");
        return false;
    }
    SetPrint(State, IsoPrintBridge);
    if (Init)
        Init(State);
    g_IsoState = State;
    g_IsoRun = Run;
    Shared::MinimalMode = true;

    std::string Boot = "print('MINI_BOOT_OK')";
    {
        std::lock_guard<std::mutex> Lock(Shared::ExecutionRequestsMutex);
        if (!Shared::ExecutionRequests.empty())
        {
            Boot = std::move(Shared::ExecutionRequests.front());
            Shared::ExecutionRequests.erase(Shared::ExecutionRequests.begin());
        }
    }
    LOGF("TaskScheduler", "isovm: initialised, running boot script (%zu bytes)", Boot.size());
    const int BootStatus = Run(State, Boot.c_str());
    LOGF("TaskScheduler", "isovm: boot status=%d", BootStatus);



    std::thread([]()
    {
        while (true)
        {
            std::string Script;
            {
                std::lock_guard<std::mutex> Lock(Shared::ExecutionRequestsMutex);
                if (!Shared::ExecutionRequests.empty())
                {
                    Script = std::move(Shared::ExecutionRequests.front());
                    Shared::ExecutionRequests.erase(Shared::ExecutionRequests.begin());
                }
            }
            if (!Script.empty() && g_IsoRun && g_IsoState)
            {
                LOGF("TaskScheduler", "isovm: exec request (%zu bytes)", Script.size());
                const int Status = g_IsoRun(g_IsoState, Script.c_str());
                LOGF("TaskScheduler", "isovm: exec status=%d", Status);
            }
            Sleep(50);
        }
    }).detach();
    (void)MainThread;
    return true;
}

static bool TryOurVmMode(lua_State* MainThread)
{
    if (!MainThread)
        return false;
    char ModulePath[MAX_PATH] = {};
    HMODULE Self = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCSTR>(&TryOurVmMode), &Self) || !Self)
        return false;
    GetModuleFileNameA(Self, ModulePath, MAX_PATH);
    const std::filesystem::path Dir = std::filesystem::path(ModulePath).parent_path();
    if (!std::filesystem::exists(Dir / "ourvm.txt"))
        return false;

    Shared::MinimalMode = true;
    Shared::OpcodeEncodeDisabled = true;
    LOGF("TaskScheduler", "init: OUR VM MODE (canonical bytecode, our load + call)");
    std::string Boot = "print('MINI_BOOT_OK')";
    {
        std::lock_guard<std::mutex> Lock(Shared::ExecutionRequestsMutex);
        if (!Shared::ExecutionRequests.empty())
        {
            Boot = std::move(Shared::ExecutionRequests.front());
            Shared::ExecutionRequests.erase(Shared::ExecutionRequests.begin());
        }
    }
    std::string Bytecode = Execution::CompileScript(Boot);
    LOGF("TaskScheduler", "minimal: compiled %zu bytes (canonical)", Bytecode.size());
    const int Status = OurLoadPOD(MainThread, "=minimal", Bytecode.c_str(), Bytecode.size());
    LOGF("TaskScheduler", "minimal: our load status=%d", Status);
    if (Status == LUA_OK)
        OurCallPOD(MainThread);
    return true;
}

static lua_State* PickEngineThread(lua_State* Main)
{
    const auto Mp = reinterpret_cast<unsigned char*>(Main);
    const auto Global = *reinterpret_cast<unsigned long long*>(Mp + 0x68);
    if (!Global)
        return nullptr;
    auto Node = *reinterpret_cast<unsigned long long*>(Global + 0x50);
    for (int I = 0; I < 64 && Node; ++I)
    {
        if (reinterpret_cast<void*>(Node) == static_cast<void*>(Main))
            return nullptr;
        const auto Np = reinterpret_cast<unsigned char*>(Node);
        const auto Next = *reinterpret_cast<unsigned long long*>(Np + 0x08);
        const auto NodeGlobal = *reinterpret_cast<unsigned long long*>(Np + 0x68);
        const auto Stack = *reinterpret_cast<unsigned long long*>(Np + 0x70);
        const auto Top = *reinterpret_cast<unsigned long long*>(Np + 0x80);
        LOGF("TaskScheduler", "minimal: thread candidate 0x%llX status=%u stack=0x%llX top=0x%llX global=0x%llX",
             static_cast<unsigned long long>(Node), static_cast<unsigned>(Np[3]), Stack, Top, NodeGlobal);
        const bool Sane = NodeGlobal && Stack && Top > Stack && (Top - Stack) < 0x100000ull && Np[3] == 0;
        if (Sane)
            return reinterpret_cast<lua_State*>(Node);
        Node = Next;
    }
    return nullptr;
}

static void ExecuteEngineScript(const std::string& Source)
{
    auto L = static_cast<lua_State*>(EngineVmThread);
    if (!L)
    {
        LOGF("TaskScheduler", "engine exec: no engine thread");
        return;
    }
    LOGF("TaskScheduler", "engine exec: %zu bytes", Source.size());
    {
        const auto T0 = std::chrono::steady_clock::now();
        std::string Probe = Execution::CompileScript(Source);
        const auto T1 = std::chrono::steady_clock::now();
        LOGF("TaskScheduler", "engine exec: compile %zu bytes in %lld ms", Probe.size(),
             static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(T1 - T0).count()));
    }
    if (EngineUseScriptThread)
    {
        RunOnScriptThread(L, Source);
        return;
    }
    if (EngineUseThread)
    {
        RunOnEngineThread(L, Source);
        return;
    }
    std::string Bytecode = Execution::CompileScript(Source);
    if (!LoadDirect(L, Bytecode))
    {
        LOGF("TaskScheduler", "engine exec: load failed");
        return;
    }
    SetupFrame(L);
    const int Status = RunInterpCpp(L);
    LOGF("TaskScheduler", "engine exec: interpreter status=%d", Status);
}

static void StartRequestPoller()
{
    static bool Started = false;
    if (Started)
        return;
    Started = true;
    std::thread([]()
    {
        while (true)
        {
            std::string Script;
            {
                std::lock_guard<std::mutex> Lock(Shared::ExecutionRequestsMutex);
                if (!Shared::ExecutionRequests.empty())
                {
                    Script = std::move(Shared::ExecutionRequests.front());
                    Shared::ExecutionRequests.erase(Shared::ExecutionRequests.begin());
                }
            }
            if (!Script.empty())
            {
                LOGF("TaskScheduler", "minimal: exec request received (%zu bytes): %s",
                     Script.size(), Script.c_str());
                if (EngineVmMode && !EngineUseGameThread)
                    ExecuteEngineScript(Script);
            }
            Sleep(50);
        }
    }).detach();
}

static void CraftThreadUserdata(lua_State* L)
{
    __try
    {
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        const auto Existing = *reinterpret_cast<unsigned long long*>(Lp + 0x38);
        if (Existing)
        {
            auto* EB = reinterpret_cast<unsigned char*>(Existing);
            *reinterpret_cast<unsigned long long*>(EB + 0x48) = 8;
            *reinterpret_cast<unsigned long long*>(EB + 0x50) = Shared::MaxCapabilities;
            *reinterpret_cast<unsigned long long*>(EB + 0x80) = Shared::MaxCapabilities;
            if (g_RealScriptContext)
                *reinterpret_cast<unsigned long long*>(EB + 0x58) = g_RealScriptContext;
            LOGF("TaskScheduler", "minimal: patched existing userdata 0x%llX identity@48=8 caps@80=0x%llX",
                 static_cast<unsigned long long>(Existing), static_cast<unsigned long long>(Shared::MaxCapabilities));
            return;
        }
        int Id = 2;
        const auto Caps = Roblox::GetCapabilities(&Id);
        void* Mem = std::calloc(1, 0x80);
        if (!Mem)
            return;
        auto* Bytes = reinterpret_cast<unsigned char*>(Mem);
        *reinterpret_cast<int*>(Bytes + 0x48) = Id;                       // RobloxExtraSpace identity
        *reinterpret_cast<unsigned long long*>(Bytes + 0x80) = static_cast<unsigned long long>(Shared::MaxCapabilities); // capabilities
        *reinterpret_cast<unsigned long long*>(Bytes + 0x58) = g_RealScriptContext; // ScriptContext*
        *reinterpret_cast<unsigned long long*>(Lp + 0x38) = reinterpret_cast<unsigned long long>(Mem);
        LOGF("TaskScheduler", "minimal: crafted userdata 0x%llX identity@48=%d caps@80=0x%llX sc@58=0x%llX",
             reinterpret_cast<unsigned long long>(Mem), Id, static_cast<unsigned long long>(Caps), g_RealScriptContext);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: CraftThreadUserdata threw 0x%lX", GetExceptionCode());
    }
}

static void InspectAllThreadClosures(lua_State* Main)
{
    __try
    {
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        const auto* Disp = Base + 0x25A85C0;
        auto* Mp = reinterpret_cast<unsigned char*>(Main);
        const auto Global = *reinterpret_cast<unsigned long long*>(Mp + 0x68);
        if (!Global)
            return;
        auto Node = *reinterpret_cast<unsigned long long*>(Global + 0x50);
        int Logged = 0;
        for (int T = 0; T < 64 && Node && Logged < 24; ++T)
        {
            auto* Np = reinterpret_cast<unsigned char*>(Node);
            const auto Next = *reinterpret_cast<unsigned long long*>(Np + 0x08);
            const auto Stack = *reinterpret_cast<unsigned long long*>(Np + 0x70);
            const auto Top = *reinterpret_cast<unsigned long long*>(Np + 0x80);
            if (Stack && Top && Top > Stack && (Top - Stack) < 0x40000)
            {
                for (auto Slot = Stack; Slot + 16 <= Top && Logged < 24; Slot += 16)
                {
                    const unsigned int Tt = *reinterpret_cast<unsigned int*>(Slot + 0x0C);
                    if (Tt != 7)
                        continue;
                    const auto Cl = *reinterpret_cast<unsigned long long*>(Slot);
                    if (!Cl)
                        continue;
                    const auto* Cp = reinterpret_cast<unsigned char*>(Cl);
                    if (Cp[1] != 7 || Cp[6] != 0)
                        continue;
                    const auto Proto = *reinterpret_cast<unsigned long long*>(Cl + 0x18);
                    if (!Proto)
                        continue;
                    const auto* Pp = reinterpret_cast<unsigned char*>(Proto);
                    if (Pp[1] != 14)
                        continue;
                    const auto Code = *reinterpret_cast<unsigned long long*>(Proto + 0x78);
                    if (!Code)
                        continue;
                    unsigned char B[16] = {};
                    SIZE_T G = 0;
                    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(Code), B, sizeof(B), &G) || G < 16)
                        continue;
                    int Valid = 0;
                    for (int I = 0; I < 16; I += 4)
                    {
                        const int Idx = static_cast<int>(B[I]) - 10;
                        if (Idx >= 0 && Idx <= 244 && Disp[Idx] != 94)
                            ++Valid;
                    }
                    LOGF("TaskScheduler", "inspect: thread=0x%llX closure=0x%llX proto=0x%llX code=0x%llX valid=%d/4 bytes %02X %02X %02X %02X %02X %02X %02X %02X",
                         Node, Cl, Proto, Code, Valid, B[0], B[1], B[2], B[3], B[4], B[5], B[6], B[7]);
                    {
                        const auto* PQ = reinterpret_cast<const unsigned long long*>(Proto);
                        for (int Off = 0; Off < 0x100; Off += 8)
                        {
                            unsigned long long Ptr = 0;
                            SIZE_T Rg = 0;
                            if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(Proto + Off), &Ptr, sizeof(Ptr), &Rg) || !Ptr)
                                continue;
                            unsigned char C[16] = {};
                            if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(Ptr), C, sizeof(C), &Rg) || Rg < 16)
                                continue;
                            int V = 0;
                            for (int I2 = 0; I2 < 16; I2 += 4)
                            {
                                const int Ix = static_cast<int>(C[I2]) - 10;
                                if (Ix >= 0 && Ix <= 244 && Disp[Ix] != 94)
                                    ++V;
                            }
                            if (V >= 3)
                                LOGF("TaskScheduler", "inspect: codecand cl=0x%llX off=0x%X ptr=0x%llX valid=%d/4 %02X %02X %02X %02X %02X %02X %02X %02X",
                                     Cl, Off, Ptr, V, C[0], C[1], C[2], C[3], C[4], C[5], C[6], C[7]);
                        }
                    }
                    ++Logged;
                }
            }
            Node = Next;
        }
        LOGF("TaskScheduler", "inspect: all-thread scan logged %d closures", Logged);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "inspect: all-thread scan threw 0x%lX", GetExceptionCode());
    }
}

static void InspectRealClosures(lua_State* L)
{
    __try
    {
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        const auto* Disp = Base + 0x25A85C0;
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        const auto Stack = *reinterpret_cast<unsigned long long*>(Lp + 0x70);
        const auto Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
        if (!Stack || !Top || Top <= Stack)
            return;
        int Found = 0;
        for (auto Slot = Stack; Slot + 16 <= Top && Found < 8; Slot += 16)
        {
            const unsigned int Tt = *reinterpret_cast<unsigned int*>(Slot + 0x0C);
            if (Tt != 7)
                continue;
            const auto Cl = *reinterpret_cast<unsigned long long*>(Slot);
            if (!Cl)
                continue;
            const auto* Cp = reinterpret_cast<unsigned char*>(Cl);
            if (Cp[1] != 7 || Cp[6] != 0)
                continue;
            const auto Proto = *reinterpret_cast<unsigned long long*>(Cl + 0x18);
            if (!Proto)
                continue;
            const auto* Pp = reinterpret_cast<unsigned char*>(Proto);
            if (Pp[1] != 14)
                continue;
            ++Found;
            LOGF("TaskScheduler", "inspect: closure=0x%llX proto=0x%llX", Cl, Proto);
            for (unsigned long long Off = 0x38; Off <= 0xA8; Off += 8)
            {
                const auto Ptr = *reinterpret_cast<unsigned long long*>(Proto + Off);
                if (!Ptr || Ptr < 0x10000)
                    continue;
                unsigned char Code[32] = {};
                SIZE_T G = 0;
                if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(Ptr), Code, sizeof(Code), &G) || G < 8)
                    continue;
                int Valid = 0, Total = 0;
                for (int I = 0; I + 4 <= (int)G && Total < 8; I += 4)
                {
                    const int Op = Code[I];
                    const int Idx = Op - 10;
                    ++Total;
                    if (Idx >= 0 && Idx <= 244 && Disp[Idx] != 94)
                        ++Valid;
                }
                if (Valid > 0)
                    LOGF("TaskScheduler", "inspect: proto+%02llX -> 0x%llX valid %d/%d bytes %02X %02X %02X %02X %02X %02X %02X %02X",
                         Off, Ptr, Valid, Total, Code[0], Code[1], Code[2], Code[3], Code[4], Code[5], Code[6], Code[7]);
            }
        }
        LOGF("TaskScheduler", "inspect: real closures found %d", Found);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "inspect: threw 0x%lX", GetExceptionCode());
    }
}

static void ForceIdentityTLS(int Identity)
{
    __try
    {
        const uintptr_t IdentityPointer = *reinterpret_cast<uintptr_t*>(Offsets::RobloxThread::IdentityPtr);
        LOGF("TaskScheduler", "minimal: identity ptr slot=0x%llX", static_cast<unsigned long long>(IdentityPointer));
        if (!IdentityPointer || IdentityPointer > 0xFFFFFFFFFFFFull)
            return;
        const uintptr_t S = Roblox::GetIdentityStruct(IdentityPointer);
        LOGF("TaskScheduler", "minimal: identity struct=0x%llX", static_cast<unsigned long long>(S));
        if (!S)
            return;
        const int Old = *reinterpret_cast<int32_t*>(S);
        *reinterpret_cast<int32_t*>(S) = Identity;
        *reinterpret_cast<uintptr_t*>(S + Offsets::Capabilities::GetCapabilities) = Roblox::GetCapabilities(&Identity);
        LOGF("TaskScheduler", "minimal: identity %d -> %d at struct", Old, Identity);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: ForceIdentityTLS threw 0x%lX", GetExceptionCode());
    }
}

static int EngineLoadSourcePOD(lua_State* L, const char* Source)
{
    __try
    {
        using Fn = int(__fastcall*)(lua_State*, const char*);
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        return reinterpret_cast<Fn>(Base + 0x4122AA0)(L, Source);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: engine source load threw 0x%lX rip=0x%llX addr=0x%llX", GetExceptionCode(), g_fault_rip, g_fault_addr);
        g_fault_rip = 0;
        return -1;
    }
}

static bool LoadSource(lua_State* L, const std::string& Source)
{
    struct Blob { const char* Data; unsigned long long Size; };
    Blob Empty{ nullptr, 0ull };
    const auto Top0 = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80);
    const int Status = WrapperPOD(L, static_cast<void*>(&Empty), Source.c_str());
    LOGF("TaskScheduler", "minimal: source load status=%d", Status);
    const auto Top1 = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80);
    if (Top1 <= Top0 + 16)
        return false;
    const auto Type = *reinterpret_cast<unsigned int*>(Top1 - 4);
    LOGF("TaskScheduler", "minimal: source load top type=%u", Type);
    return Type == 7;
}

static void SetProtoCapsPOD(void* ProtoPtr)
{
    __try
    {
        task_scheduler::SetProtoCapabilities(reinterpret_cast<Proto*>(ProtoPtr), &Shared::MaxCapabilities);
        LOGF("TaskScheduler", "minimal: proto capabilities set to 0x%llX", static_cast<unsigned long long>(Shared::MaxCapabilities));
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "minimal: SetProtoCapabilities threw 0x%lX", GetExceptionCode());
    }
}

static __int64 __fastcall CapabilityCheckerHook(__int64 Set, __int64 Required, char* Name, __int64 Arg)
{
    (void)Set;
    (void)Name;
    (void)Arg;
    return Required;
}

static int SuspendOtherThreadsPOD(HANDLE* Out, int Max)
{
    int Count = 0;
    HANDLE Snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (Snap == INVALID_HANDLE_VALUE)
        return 0;
    THREADENTRY32 Entry{};
    Entry.dwSize = sizeof(Entry);
    const DWORD Me = GetCurrentThreadId();
    if (Thread32First(Snap, &Entry))
    {
        do
        {
            if (Entry.th32OwnerProcessID == GetCurrentProcessId() && Entry.th32ThreadID != Me && Count < Max)
            {
                HANDLE H = OpenThread(THREAD_SUSPEND_RESUME, FALSE, Entry.th32ThreadID);
                if (H)
                {
                    SuspendThread(H);
                    Out[Count++] = H;
                }
            }
        } while (Thread32Next(Snap, &Entry));
    }
    CloseHandle(Snap);
    return Count;
}

static void PatchCheckerPOD()
{
    __try
    {
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        auto Target = Base + 0x77C790;
        DWORD Old = 0;
        if (!VirtualProtect(Target, 16, PAGE_EXECUTE_READWRITE, &Old))
        {
            LOGF("TaskScheduler", "engine: capability bypass VirtualProtect failed %lu", GetLastError());
            return;
        }
        Target[0] = 0xE9;
        const auto Rel = reinterpret_cast<__int64>(&CapabilityCheckerHook) - reinterpret_cast<__int64>(Target + 5);
        *reinterpret_cast<int*>(Target + 1) = static_cast<int>(Rel);
        VirtualProtect(Target, 16, Old, &Old);
        FlushInstructionCache(GetCurrentProcess(), Target, 16);
        LOGF("TaskScheduler", "engine: capability checker bypass installed at 0x77C790");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: capability bypass threw 0x%lX", GetExceptionCode());
    }
}

static void InstallCapabilityBypass()
{
    HANDLE Suspended[512] = {};
    const int Count = SuspendOtherThreadsPOD(Suspended, 512);
    PatchCheckerPOD();
    for (int I = 0; I < Count; ++I)
    {
        ResumeThread(Suspended[I]);
        CloseHandle(Suspended[I]);
    }
}

static bool IsImagePointer(unsigned long long Ptr)
{
    auto Base = reinterpret_cast<unsigned long long>(GetModuleHandleW(nullptr));
    return Ptr >= Base && Ptr < Base + 0x9368000;
}

static void ScanPatchCapabilitySets()
{
    __try
    {
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        SYSTEM_INFO Si{};
        GetSystemInfo(&Si);
        unsigned long long Addr = reinterpret_cast<unsigned long long>(Si.lpMinimumApplicationAddress);
        const unsigned long long Max = reinterpret_cast<unsigned long long>(Si.lpMaximumApplicationAddress);
        unsigned char* Buf = static_cast<unsigned char*>(VirtualAlloc(nullptr, 0x100000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!Buf)
            return;
        int Candidates = 0;
        int Patched = 0;
        while (Addr < Max)
        {
            MEMORY_BASIC_INFORMATION M{};
            if (!VirtualQuery(reinterpret_cast<LPCVOID>(Addr), &M, sizeof(M)))
                break;
            if (M.State == MEM_COMMIT && M.Type == MEM_PRIVATE && !(M.Protect & PAGE_GUARD) &&
                (M.Protect == PAGE_READWRITE || M.Protect == PAGE_READONLY || M.Protect == PAGE_WRITECOPY))
            {
                SIZE_T Total = M.RegionSize;
                auto* RBase = static_cast<unsigned char*>(M.BaseAddress);
                for (SIZE_T Off = 0; Off + 0x40 < Total; Off += 8)
                {
                    auto* Candidate = reinterpret_cast<unsigned long long*>(RBase + Off);
                    const auto Caps = Candidate[5];
                    const auto LazyFn = Candidate[6];
                    const auto Arg = Candidate[3];
                    if (!Caps || Caps > 0xFFFFFFFFull)
                        continue;
                    if (!IsImagePointer(LazyFn))
                        continue;
                    if (!Arg)
                        continue;
                    ++Candidates;
                    if (Patched < 64)
                    {
                        Candidate[5] = Shared::MaxCapabilities;
                        Candidate[6] = 0;
                        ++Patched;
                    }
                }
            }
            Addr = reinterpret_cast<unsigned long long>(M.BaseAddress) + M.RegionSize;
            if (Addr <= reinterpret_cast<unsigned long long>(M.BaseAddress))
                break;
        }
        VirtualFree(Buf, 0, MEM_RELEASE);
        LOGF("TaskScheduler", "engine: capability set scan candidates=%d patched=%d", Candidates, Patched);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: capability scan threw 0x%lX", GetExceptionCode());
    }
}

static std::atomic<bool> g_minimalInitialized = false;

static void InstallParallelWriteBypass()
{
    __try
    {
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        auto Target = Base + 0x4109BE0;
        DWORD Old = 0;
        if (!VirtualProtect(Target, 16, PAGE_EXECUTE_READWRITE, &Old))
        {
            LOGF("TaskScheduler", "engine: parallel bypass VirtualProtect failed %lu", GetLastError());
            return;
        }
        Target[0] = 0xC3;
        VirtualProtect(Target, 16, Old, &Old);
        FlushInstructionCache(GetCurrentProcess(), Target, 16);
        LOGF("TaskScheduler", "engine: property parallel-write raiser patched to ret");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: parallel bypass threw 0x%lX", GetExceptionCode());
    }
}

static void InstallParallelWriteBypassDecl();
static bool ValidEngineState(unsigned long long Addr, unsigned long long Global)
{
    if (!Addr)
        return false;
    auto* B = reinterpret_cast<unsigned char*>(Addr);
    __try
    {
        if (B[1] != 9)
            return false;
        if (*reinterpret_cast<unsigned long long*>(B + 0x68) != Global)
            return false;
        const auto Stack = *reinterpret_cast<unsigned long long*>(B + 0x70);
        const auto Last = *reinterpret_cast<unsigned long long*>(B + 0x60);
        const auto Base = *reinterpret_cast<unsigned long long*>(B + 0x78);
        const auto Top = *reinterpret_cast<unsigned long long*>(B + 0x80);
        const auto Frames = *reinterpret_cast<unsigned long long*>(B + 0x20);
        const auto Current = *reinterpret_cast<unsigned long long*>(B + 0x58);
        const auto End = *reinterpret_cast<unsigned long long*>(B + 0x18);
        if (!Stack || !Last || Last < Stack || (Last - Stack) > 0x4000000ull)
            return false;
        if (Base < Stack || Top < Base || Top > Last)
            return false;
        if (!Frames || Current < Frames || End < Current || (End - Frames) > 0x1000000ull)
            return false;
        if (((Current - Frames) % 0x30) != 0)
            return false;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static lua_State* FindRobloxLuaState(unsigned long long ScriptContext, unsigned long long Global)
{
    if (!ScriptContext || !Global)
        return nullptr;
    for (unsigned long long Off = 0; Off <= 0x1000; Off += 8)
    {
        unsigned int Enc[2] = {};
        SIZE_T Got = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(ScriptContext + Off), Enc, sizeof(Enc), &Got) || Got != sizeof(Enc))
            continue;
        if (!Enc[0] && !Enc[1])
            continue;
        const unsigned int E0 = Enc[0];
        const unsigned int E1 = Enc[1];
        const unsigned int AddrLow = static_cast<unsigned int>(ScriptContext + Off);
        const unsigned int Ops[4][2] = {
            { E0 - AddrLow, E1 - AddrLow },
            { AddrLow + E0, AddrLow + E1 },
            { AddrLow ^ E0, AddrLow ^ E1 },
            { AddrLow - E0, AddrLow - E1 }
        };
        for (int I = 0; I < 4; ++I)
        {
            const unsigned long long Ptr =
                (static_cast<unsigned long long>(Ops[I][1]) << 32) | static_cast<unsigned long long>(Ops[I][0]);
            if (ValidEngineState(Ptr, Global))
                return reinterpret_cast<lua_State*>(Ptr);
        }
    }
    return nullptr;
}

static void(__fastcall* g_OriginalThreadHook)(lua_State*, lua_State*) = nullptr;

static void __fastcall ThreadSecurityHook(lua_State* Parent, lua_State* Child)
{
    if (g_OriginalThreadHook && Parent != nullptr)
        g_OriginalThreadHook(Parent, Child);
    __try
    {
        if (Child)
        {
            auto* Cp = reinterpret_cast<unsigned char*>(Child);
            const auto Ctx = *reinterpret_cast<unsigned long long*>(Cp + 0x48);
            if (Ctx)
            {
                auto* Mask = reinterpret_cast<unsigned long long*>(Ctx + 0x48);
                *Mask |= 0x400100000ull;
                LOGF("TaskScheduler", "engine: thread hook child=0x%llX ctx=0x%llX mask=0x%llX",
                     reinterpret_cast<unsigned long long>(Child), Ctx, *Mask);
            }
            const auto Ud = *reinterpret_cast<unsigned long long*>(Cp + 0x38);
            if (Ud && Ud > 0x10000)
            {
                auto* Identity = reinterpret_cast<unsigned long long*>(Ud + 0x30);
                auto* Caps = reinterpret_cast<unsigned long long*>(Ud + 0x48);
                *Identity = 2;
                *Caps = ~0ull;
                LOGF("TaskScheduler", "engine: thread hook userdata=0x%llX caps=0x%llX", Ud, *Caps);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

static bool InstallThreadSecurityHook(lua_State* MainThread)
{
    __try
    {
        auto* Mp = reinterpret_cast<unsigned char*>(MainThread);
        const auto Global = *reinterpret_cast<unsigned long long*>(Mp + 0x68);
        if (!Global)
            return false;
        auto* Slot = reinterpret_cast<void**>(Global + 0x658);
        if (!*Slot)
        {
            LOGF("TaskScheduler", "engine: thread hook slot empty");
            return false;
        }
        g_OriginalThreadHook = reinterpret_cast<void(__fastcall*)(lua_State*, lua_State*)>(*Slot);
        *Slot = reinterpret_cast<void*>(&ThreadSecurityHook);
        LOGF("TaskScheduler", "engine: thread security hook installed original=0x%llX",
             reinterpret_cast<unsigned long long>(g_OriginalThreadHook));
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: thread hook install threw 0x%lX", GetExceptionCode());
        return false;
    }
}

static void ArmCapsProbe()
{
    auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    auto Target = Base + 0x4120150;
    DWORD Old = 0;
    if (!VirtualProtect(Target, 16, PAGE_EXECUTE_READWRITE, &Old))
        return;
    g_caps_probe_original = Target[0];
    g_caps_probe_addr = reinterpret_cast<unsigned long long>(Target);
    Target[0] = 0xCC;
    VirtualProtect(Target, 16, Old, &Old);
    FlushInstructionCache(GetCurrentProcess(), Target, 16);
    LOGF("TaskScheduler", "engine: caps probe armed at 0x%llX", g_caps_probe_addr);
}

static void DisarmCapsProbe()
{
    if (!g_caps_probe_addr)
        return;
    auto Target = reinterpret_cast<unsigned char*>(g_caps_probe_addr);
    DWORD Old = 0;
    if (!VirtualProtect(Target, 16, PAGE_EXECUTE_READWRITE, &Old))
        return;
    Target[0] = g_caps_probe_original;
    VirtualProtect(Target, 16, Old, &Old);
    FlushInstructionCache(GetCurrentProcess(), Target, 16);
    if (g_caps_probe_count)
        LOGF("TaskScheduler", "engine: caps probe hits=%ld", g_caps_probe_count);
    g_caps_probe_addr = 0;
}

static void OverrideCapsResolver()
{
    __try
    {
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        auto Target = Base + 0x4120150;
        DWORD Old = 0;
        if (!VirtualProtect(Target, 16, PAGE_EXECUTE_READWRITE, &Old))
        {
            LOGF("TaskScheduler", "engine: caps override VirtualProtect failed %lu", GetLastError());
            return;
        }
        const unsigned char Stub[9] = { 0x48, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF, 0xC3, 0x90 };
        memcpy(Target, Stub, sizeof(Stub));
        VirtualProtect(Target, 16, Old, &Old);
        FlushInstructionCache(GetCurrentProcess(), Target, 16);
        LOGF("TaskScheduler", "engine: caps resolver overridden to return ~0");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: caps override threw 0x%lX", GetExceptionCode());
    }
}

static void RunEngineSourceOnState(lua_State* L, const std::string& Source);
static void EnginePushGlobals(lua_State* L);

static uintptr_t GameStepHook(uintptr_t Job, uintptr_t Stats)
{
    uintptr_t Result = 0;
    if (Shared::OriginalStepFunction)
    {
        const auto Original = Shared::OriginalStepFunction;
        Result = Original(Job, Stats);
    }
    if (!EngineVmMode)
        return Result;
    std::string Script;
    {
        std::lock_guard<std::mutex> Lock(Shared::ExecutionRequestsMutex);
        if (!Shared::ExecutionRequests.empty())
        {
            Script = std::move(Shared::ExecutionRequests.front());
            Shared::ExecutionRequests.erase(Shared::ExecutionRequests.begin());
        }
    }
    if (!Script.empty())
    {
        auto L = static_cast<lua_State*>(Shared::RobloxState);
        LOGF("TaskScheduler", "game-thread: executing %zu bytes", Script.size());
        RunEngineSourceOnState(L, Script);
    }
    return Result;
}

static bool InstallGameThreadExecutor()
{
    if (!Shared::LastDataModel)
        Shared::LastDataModel = task_scheduler::GetDataModel();
    uintptr_t Job = 0;
    if (Shared::LastWaitingHybridScriptsJob)
        Job = *reinterpret_cast<uintptr_t*>(Shared::LastWaitingHybridScriptsJob);
    if (!Job)
        Job = task_scheduler::GetJobByTypeName("WaitingHybridScriptsJob(Default;Ugc)");
    if (!Job)
    {
        LOGF("TaskScheduler", "game-thread: job not found");
        return false;
    }
    uintptr_t* JobVTable = *reinterpret_cast<uintptr_t**>(Job);
    if (!JobVTable)
        return false;
    if (!Shared::HybridJobVtable)
        Shared::HybridJobVtable = new uintptr_t[9];
    memcpy(Shared::HybridJobVtable, JobVTable, sizeof(uintptr_t) * 9);
    Shared::OriginalStepFunction = reinterpret_cast<Shared::JobStep_t>(JobVTable[8]);
    Shared::HybridJobVtable[8] = reinterpret_cast<uintptr_t>(&GameStepHook);
    Shared::LastWaitingHybridScriptsJob = Job;
    *reinterpret_cast<uintptr_t**>(Job) = Shared::HybridJobVtable;
    LOGF("TaskScheduler", "game-thread: scheduler hook installed job=0x%llX", static_cast<unsigned long long>(Job));
    return true;
}

static void RunEngineSourceOnState(lua_State* L, const std::string& Source)
{
    if (!L)
        return;
    std::string Bytecode = Execution::CompileScript(Source);
    if (!LoadDirect(L, Bytecode))
    {
        LOGF("TaskScheduler", "game-thread: load failed");
        return;
    }
    EngineCall(L);
}

static unsigned long long SetAlpenSecurityPOD(lua_State* L)
{
    unsigned long long Ctx = 0;
    __try
    {
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        Ctx = *reinterpret_cast<unsigned long long*>(Lp + 0x48);
        if (Ctx)
        {
            *reinterpret_cast<unsigned long long*>(Ctx + 0x30) = 8;
            *reinterpret_cast<unsigned long long*>(Ctx + 0x48) = ~0ull;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Ctx = 0;
    }
    return Ctx;
}

static bool TryAlpenStyleExecution(lua_State* L, const std::string& Source)
{
    if (!L)
        return false;
    const unsigned long long Ctx = SetAlpenSecurityPOD(L);
    LOGF("TaskScheduler", "alpen: ctx=0x%llX identity/mask set", Ctx);
    std::string Bytecode = Execution::CompileScript(Source);
    if (!LoadDirect(L, Bytecode))
    {
        LOGF("TaskScheduler", "alpen: load failed");
        return false;
    }
    const int Deferred = TaskDeferPOD(L, 0x4305390);
    LOGF("TaskScheduler", "alpen: TaskDefer=%d", Deferred);
    return true;
}

static void EnableClientHttp()
{
    __try
    {
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        const unsigned long long Branches[2] = { 0x3B51C48ull, 0x3B51C5Eull };
        DWORD Old = 0;
        for (unsigned long long Rva : Branches)
        {
            auto Target = Base + Rva;
            if (!VirtualProtect(Target, 2, PAGE_EXECUTE_READWRITE, &Old))
                continue;
            if (Target[0] == 0x74)
                Target[0] = 0xEB;
            VirtualProtect(Target, 2, Old, &Old);
            FlushInstructionCache(GetCurrentProcess(), Target, 2);
        }
        {
            auto Target = Base + 0x3B51CD3ull;
            if (VirtualProtect(Target, 6, PAGE_EXECUTE_READWRITE, &Old))
            {
                memset(Target, 0x90, 6);
                VirtualProtect(Target, 6, Old, &Old);
                FlushInstructionCache(GetCurrentProcess(), Target, 6);
            }
        }
        LOGF("TaskScheduler", "engine: client HttpService gate patched");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: EnableClientHttp threw 0x%lX", GetExceptionCode());
    }
}

static void ForceHttpEnabledOnServices()
{
    __try
    {
        const auto DataModel = task_scheduler::GetDataModel();
        if (!DataModel)
            return;
        const auto Begin = *reinterpret_cast<unsigned long long*>(DataModel + 0x98);
        const auto End = *reinterpret_cast<unsigned long long*>(DataModel + 0xA0);
        if (!Begin || End <= Begin || (End - Begin) > 16 * 4096)
            return;
        const unsigned long long Count = (End - Begin) / 16;
        for (unsigned long long I = 0; I < Count; ++I)
        {
            const auto Slot = Begin + I * 16;
            const auto Inst = *reinterpret_cast<unsigned long long*>(Slot);
            if (!Inst)
                continue;
            char ClassName[64] = {};
            ProbeClassNamePOD(Inst, ClassName, sizeof(ClassName));
            if (strcmp(ClassName, "HttpService") == 0)
            {
                *reinterpret_cast<unsigned char*>(Inst + 0xA8) = 1;
                *reinterpret_cast<unsigned char*>(Inst + 0x110) = 1;
                LOGF("TaskScheduler", "engine: HttpService instance 0x%llX enabled byte set", Inst);
                return;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: ForceHttpEnabled threw 0x%lX", GetExceptionCode());
    }
}

typedef int(__cdecl* LuaCFn)(lua_State*);
struct EngineLuaLReg { const char* name; LuaCFn func; };

static int __cdecl EngineProbeCFn(lua_State* L)
{
    auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    using PushInt = void(__cdecl*)(lua_State*, int);
    reinterpret_cast<PushInt>(Base + 0x254CBA0)(L, 42);
    return 1;
}

static void RegisterEngineEnvironment(lua_State* L)
{
    __try
    {
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        EngineLuaLReg Regs[] = {
            { "probe", &EngineProbeCFn },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(Base + 0x255FF60)(L, "exec", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr)) + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16; // exec
        LOGF("TaskScheduler", "engine: env registered (exec.probe) via luaL_register");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: RegisterEngineEnvironment threw 0x%lX", GetExceptionCode());
    }
}

#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")

static unsigned char* EngineBase()
{
    return reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
}

static void EnginePushInt(lua_State* L, int Value)
{
    using Fn = void(__cdecl*)(lua_State*, int);
    reinterpret_cast<Fn>(EngineBase() + 0x254CBA0)(L, Value);
}

static void EnginePushVF(lua_State* L, const char* Fmt, ...)
{
    using Fn = void(__cdecl*)(lua_State*, const char*, va_list);
    va_list Ap;
    va_start(Ap, Fmt);
    reinterpret_cast<Fn>(EngineBase() + 0x2584460)(L, Fmt, Ap);
    va_end(Ap);
}

static void EnginePushString(lua_State* L, const std::string& Value)
{
    EnginePushVF(L, "%s", Value.c_str());
}

static void EnginePushBoolRaw(lua_State* L, bool Value)
{
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    unsigned long long Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    *reinterpret_cast<unsigned long long*>(Top) = Value ? 1ull : 0ull;
    *reinterpret_cast<unsigned int*>(Top + 0x0C) = 1u;
    *reinterpret_cast<unsigned long long*>(Lp + 0x80) = Top + 16;
}

static void EnginePushGlobals(lua_State* L)
{
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    const unsigned long long Gt = *reinterpret_cast<unsigned long long*>(Lp + 0x50);
    unsigned long long Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    *reinterpret_cast<unsigned long long*>(Top) = Gt;
    *reinterpret_cast<unsigned int*>(Top + 0x0C) = 6u;
    *reinterpret_cast<unsigned long long*>(Lp + 0x80) = Top + 16;
}

static void EnginePushNilRaw(lua_State* L)
{
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    unsigned long long Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    *reinterpret_cast<unsigned long long*>(Top) = 0ull;
    *reinterpret_cast<unsigned int*>(Top + 0x0C) = 0u;
    *reinterpret_cast<unsigned long long*>(Lp + 0x80) = Top + 16;
}

static std::string EngineArgString(lua_State* L, int Index)
{
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    const unsigned long long Base = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
    if (!Base)
        return {};
    const unsigned long long Slot = Base + static_cast<unsigned long long>(Index - 1) * 16;
    const unsigned int Tag = *reinterpret_cast<unsigned int*>(Slot + 0x0C);
    if (Tag != 5)
        return {};
    const auto Str = *reinterpret_cast<unsigned long long*>(Slot);
    if (!Str)
        return {};
    const int Len = *reinterpret_cast<int*>(Str + 0x14);
    if (Len <= 0)
        return {};
    const char* Data = reinterpret_cast<const char*>(Str + 0x18);
    return std::string(Data, Len);
}

static std::string WinHttpGet(const std::string& Url)
{
    std::string Result;
    std::wstring WUrl(Url.begin(), Url.end());
    URL_COMPONENTS Components = {};
    Components.dwStructSize = sizeof(Components);
    Components.dwHostNameLength = static_cast<DWORD>(-1);
    Components.dwUrlPathLength = static_cast<DWORD>(-1);
    Components.dwSchemeLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(WUrl.c_str(), 0, 0, &Components))
        return Result;
    std::wstring Host(Components.lpszHostName, Components.dwHostNameLength);
    std::wstring Path(Components.lpszUrlPath, Components.dwUrlPathLength);
    const bool Https = Components.nScheme == INTERNET_SCHEME_HTTPS;
    HINTERNET Session = WinHttpOpen(L"Lunar/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!Session)
        return Result;
    WinHttpSetTimeouts(Session, 5000, 5000, 5000, 5000);
    HINTERNET Connect = WinHttpConnect(Session, Host.c_str(), Components.nPort, 0);
    if (Connect)
    {
        HINTERNET Request = WinHttpOpenRequest(Connect, L"GET", Path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, Https ? WINHTTP_FLAG_SECURE : 0);
        if (Request)
        {
            if (WinHttpSendRequest(Request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(Request, nullptr))
            {
                DWORD Available = 0;
                do
                {
                    Available = 0;
                    if (!WinHttpQueryDataAvailable(Request, &Available) || Available == 0)
                        break;
                    std::string Chunk(Available, '\0');
                    DWORD Read = 0;
                    if (!WinHttpReadData(Request, Chunk.data(), Available, &Read) || Read == 0)
                        break;
                    Result.append(Chunk.data(), Read);
                } while (Available > 0);
            }
            WinHttpCloseHandle(Request);
        }
        WinHttpCloseHandle(Connect);
    }
    WinHttpCloseHandle(Session);
    return Result;
}

static const char B64Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static std::string Base64Encode(const std::string& Input)
{
    std::string Out;
    int Val = 0;
    int Bits = -6;
    for (unsigned char C : Input)
    {
        Val = (Val << 8) + C;
        Bits += 8;
        while (Bits >= 0)
        {
            Out.push_back(B64Alphabet[(Val >> Bits) & 0x3F]);
            Bits -= 6;
        }
    }
    if (Bits > -6)
        Out.push_back(B64Alphabet[((Val << 8) >> (Bits + 8)) & 0x3F]);
    while (Out.size() % 4)
        Out.push_back('=');
    return Out;
}

static int __cdecl EnvIdentify(lua_State* L)
{
    EnginePushString(L, "Lunar");
    return 1;
}

static int __cdecl EnvVersion(lua_State* L)
{
    EnginePushString(L, "1.0.0");
    return 1;
}

static int __cdecl EnvCheckCaller(lua_State* L)
{
    EnginePushBoolRaw(L, true);
    return 1;
}

static int __cdecl EnvIsLClosure(lua_State* L)
{
    EnginePushBoolRaw(L, true);
    return 1;
}

static int __cdecl EnvIsCClosure(lua_State* L)
{
    EnginePushBoolRaw(L, false);
    return 1;
}

static int __cdecl EnvGetIdentity(lua_State* L)
{
    EnginePushInt(L, 8);
    return 1;
}

static int __cdecl EnvHttpGet(lua_State* L)
{
    try
    {
        const std::string Url = EngineArgString(L, 1);
        if (Url.empty())
        {
            EnginePushNilRaw(L);
            return 1;
        }
        const std::string Body = WinHttpGet(Url);
        LOGF("TaskScheduler", "httpget: url=%s size=%zu", Url.c_str(), Body.size());
        EnginePushString(L, Body);
    }
    catch (...) { EnginePushNilRaw(L); }
    return 1;
}

static int __cdecl EnvWriteFile(lua_State* L)
{
    const std::string Path = EngineArgString(L, 1);
    const std::string Data = EngineArgString(L, 2);
    std::error_code Ec;
    std::filesystem::create_directories(std::filesystem::path(Path).parent_path(), Ec);
    std::ofstream Out(Path, std::ios::binary);
    if (!Out)
    {
        EnginePushBoolRaw(L, false);
        return 1;
    }
    Out.write(Data.data(), static_cast<std::streamsize>(Data.size()));
    EnginePushBoolRaw(L, true);
    return 1;
}

static int __cdecl EnvReadFile(lua_State* L)
{
    const std::string Path = EngineArgString(L, 1);
    std::ifstream In(Path, std::ios::binary);
    if (!In)
    {
        EnginePushNilRaw(L);
        return 1;
    }
    std::string Data((std::istreambuf_iterator<char>(In)), std::istreambuf_iterator<char>());
    LOGF("TaskScheduler", "readfile: path=%s size=%zu", Path.c_str(), Data.size());
    EnginePushString(L, Data);
    return 1;
}

static int __cdecl EnvIsFile(lua_State* L)
{
    const std::string Path = EngineArgString(L, 1);
    std::error_code Ec;
    EnginePushBoolRaw(L, std::filesystem::is_regular_file(Path, Ec));
    return 1;
}

static int __cdecl EnvIsFolder(lua_State* L)
{
    const std::string Path = EngineArgString(L, 1);
    std::error_code Ec;
    EnginePushBoolRaw(L, std::filesystem::is_directory(Path, Ec));
    return 1;
}

static int __cdecl EnvMakeFolder(lua_State* L)
{
    const std::string Path = EngineArgString(L, 1);
    std::error_code Ec;
    std::filesystem::create_directories(Path, Ec);
    EnginePushBoolRaw(L, !Ec);
    return 1;
}

static int __cdecl EnvBase64Encode(lua_State* L)
{
    try { EnginePushString(L, Base64Encode(EngineArgString(L, 1))); }
    catch (...) { EnginePushNilRaw(L); }
    return 1;
}

static int __cdecl EnvDebugArgs(lua_State* L)
{
    char Buffer[320] = {};
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    const unsigned long long Base = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
    const unsigned long long Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    const unsigned Tag0 = Base ? *reinterpret_cast<unsigned int*>(Base + 0x0C) : 0;
    const unsigned long long Val0 = Base ? *reinterpret_cast<unsigned long long*>(Base) : 0;
    const unsigned Tag1 = Base ? *reinterpret_cast<unsigned int*>(Base + 16 + 0x0C) : 0;
    const unsigned long long Val1 = Base ? *reinterpret_cast<unsigned long long*>(Base + 16) : 0;
    const unsigned long long FnTag = Base ? *reinterpret_cast<unsigned int*>(Base - 16 + 0x0C) : 0;
    unsigned Str10 = 0, Str14 = 0;
    unsigned long long Str18 = 0;
    if (Tag0 == 5 && Val0)
    {
        Str10 = *reinterpret_cast<unsigned int*>(Val0 + 0x10);
        Str14 = *reinterpret_cast<unsigned int*>(Val0 + 0x14);
        Str18 = *reinterpret_cast<unsigned long long*>(Val0 + 0x18);
    }
    sprintf_s(Buffer, "base=0x%llX top=0x%llX t0=%u v0=0x%llX t1=%u s10=%u s14=%u q18=0x%llX",
              Base, Top, Tag0, Val0, Tag1, Str10, Str14, Str18);
    EnginePushString(L, Buffer);
    return 1;
}

static int __cdecl EnvEchoShift(lua_State* L)
{
    try
    {
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        const unsigned long long Base = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
        const unsigned long long Slot = Base + 16;
        const unsigned int Tag = *reinterpret_cast<unsigned int*>(Slot + 0x0C);
        if (Tag == 5)
        {
            const auto Str = *reinterpret_cast<unsigned long long*>(Slot);
            const int Len = *reinterpret_cast<int*>(Str + 0x14);
            const char* Data = *reinterpret_cast<char**>(Str + 0x18);
            EnginePushString(L, std::string(Data, Len));
        }
        else
            EnginePushString(L, "tag:" + std::to_string(Tag));
    }
    catch (...) { EnginePushNilRaw(L); }
    return 1;
}

static int __cdecl EnvArgLen(lua_State* L)
{
    try { EnginePushInt(L, static_cast<int>(EngineArgString(L, 1).size())); }
    catch (...) { EnginePushInt(L, -1); }
    return 1;
}

static int __cdecl EnvEcho(lua_State* L)
{
    try { EnginePushString(L, EngineArgString(L, 1)); }
    catch (...) { EnginePushNilRaw(L); }
    return 1;
}

static void RegisterEngineEnvironmentV2(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "identifyexecutor", &EnvIdentify },
            { "getexecutorname", &EnvIdentify },
            { "getversion", &EnvVersion },
            { "checkcaller", &EnvCheckCaller },
            { "islclosure", &EnvIsLClosure },
            { "iscclosure", &EnvIsCClosure },
            { "isexecutorclosure", &EnvIsLClosure },
            { "getidentity", &EnvGetIdentity },
            { "getthreadidentity", &EnvGetIdentity },
            { "HttpGet", &EnvHttpGet },
            { "HttpGetAsync", &EnvHttpGet },
            { "writefile", &EnvWriteFile },
            { "readfile", &EnvReadFile },
            { "isfile", &EnvIsFile },
            { "isfolder", &EnvIsFolder },
            { "makefolder", &EnvMakeFolder },
            { "base64_encode", &EnvBase64Encode },
            { "arglen", &EnvArgLen },
            { "debugargs", &EnvDebugArgs },
            { "echoshift", &EnvEchoShift },
            { "echo", &EnvEcho },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec", Regs);
        LOGF("TaskScheduler", "engine: env v2 registered (identify/http/fs/base64)");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: RegisterEngineEnvironmentV2 threw 0x%lX", GetExceptionCode());
    }
}

static void EnginePushValueCopy(lua_State* L, int Index)
{
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    const unsigned long long Base = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
    const unsigned long long Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    if (!Base)
        return;
    const unsigned long long Slot = Base + static_cast<unsigned long long>(Index - 1) * 16;
    memcpy(reinterpret_cast<void*>(Top), reinterpret_cast<void*>(Slot), 16);
    *reinterpret_cast<unsigned long long*>(Lp + 0x80) = Top + 16;
}

static unsigned long long EngineArgClosure(lua_State* L, int Index)
{
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    const unsigned long long Base = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
    if (!Base)
        return 0;
    const unsigned long long Slot = Base + static_cast<unsigned long long>(Index - 1) * 16;
    const unsigned int Tag = *reinterpret_cast<unsigned int*>(Slot + 0x0C);
    if (Tag != 7)
        return 0;
    return *reinterpret_cast<unsigned long long*>(Slot);
}

static int EngineArgInteger(lua_State* L, int Index, int Fallback)
{
    __try
    {
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        const unsigned long long Base = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
        if (!Base)
            return Fallback;
        const unsigned long long Slot = Base + static_cast<unsigned long long>(Index - 1) * 16;
        const unsigned int Tag = *reinterpret_cast<unsigned int*>(Slot + 0x0C);
        if (Tag == 3)
            return static_cast<int>(*reinterpret_cast<double*>(Slot));
        if (Tag == 5)
        {
            const auto Str = *reinterpret_cast<unsigned long long*>(Slot);
            if (Str)
                return atoi(reinterpret_cast<const char*>(Str + 0x18));
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return Fallback;
}

static int __cdecl EnvSetIdentity(lua_State* L)
{
    __try
    {
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        const auto Ctx = *reinterpret_cast<unsigned long long*>(Lp + 0x48);
        if (Ctx)
            *reinterpret_cast<unsigned int*>(Ctx + 0x30) = static_cast<unsigned int>(EngineArgInteger(L, 1, 2));
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return 0;
}

static int __cdecl EnvIsLClosureReal(lua_State* L)
{
    __try
    {
        const auto Cl = EngineArgClosure(L, 1);
        if (!Cl)
        {
            EnginePushBoolRaw(L, false);
            return 1;
        }
        const unsigned char IsC = *reinterpret_cast<unsigned char*>(Cl + 0x06);
        EnginePushBoolRaw(L, IsC == 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { EnginePushBoolRaw(L, false); }
    return 1;
}

static int __cdecl EnvIsCClosureReal(lua_State* L)
{
    __try
    {
        const auto Cl = EngineArgClosure(L, 1);
        if (!Cl)
        {
            EnginePushBoolRaw(L, false);
            return 1;
        }
        const unsigned char IsC = *reinterpret_cast<unsigned char*>(Cl + 0x06);
        EnginePushBoolRaw(L, IsC != 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { EnginePushBoolRaw(L, false); }
    return 1;
}

static unsigned IdentityPOD(lua_State* L)
{
    unsigned Value = 0;
    __try
    {
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        const auto Ctx = *reinterpret_cast<unsigned long long*>(Lp + 0x48);
        if (Ctx)
            Value = *reinterpret_cast<unsigned int*>(Ctx + 0x30);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { Value = 0; }
    return Value;
}

static int __cdecl EnvIdentityValue(lua_State* L)
{
    const unsigned Identity = IdentityPOD(L);
    EnginePushInt(L, static_cast<int>(Identity));
    return 1;
}

static int __cdecl EnvLoadString(lua_State* L)
{
    try
    {
        const std::string Source = EngineArgString(L, 1);
        std::string Bytecode = Execution::CompileScript(Source);
        if (!LoadDirect(L, Bytecode))
        {
            EnginePushNilRaw(L);
            EnginePushString(L, "loadstring compile failed");
            return 2;
        }
        return 1;
    }
    catch (...)
    {
        EnginePushNilRaw(L);
        return 1;
    }
}

static int __cdecl EnvReturnSelf(lua_State* L)
{
    EnginePushValueCopy(L, 1);
    return 1;
}

static int Base64Value(char C)
{
    if (C >= 'A' && C <= 'Z') return C - 'A';
    if (C >= 'a' && C <= 'z') return C - 'a' + 26;
    if (C >= '0' && C <= '9') return C - '0' + 52;
    if (C == '+') return 62;
    if (C == '/') return 63;
    return -1;
}

static std::string Base64Decode(const std::string& Input)
{
    std::string Out;
    int Val = 0;
    int Bits = -8;
    for (unsigned char C : Input)
    {
        if (C == '=') break;
        const int D = Base64Value(static_cast<char>(C));
        if (D < 0) continue;
        Val = (Val << 6) + D;
        Bits += 6;
        if (Bits >= 0)
        {
            Out.push_back(static_cast<char>((Val >> Bits) & 0xFF));
            Bits -= 8;
        }
    }
    return Out;
}

static int __cdecl EnvBase64Decode(lua_State* L)
{
    try { EnginePushString(L, Base64Decode(EngineArgString(L, 1))); }
    catch (...) { EnginePushNilRaw(L); }
    return 1;
}

static void RegisterEngineEnvironmentV3(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "getidentity", &EnvIdentityValue },
            { "getthreadidentity", &EnvIdentityValue },
            { "setidentity", &EnvSetIdentity },
            { "setthreadidentity", &EnvSetIdentity },
            { "checkcaller", &EnvCheckCaller },
            { "islclosure", &EnvIsLClosureReal },
            { "iscclosure", &EnvIsCClosureReal },
            { "isexecutorclosure", &EnvIsLClosureReal },
            { "newcclosure", &EnvReturnSelf },
            { "clonefunction", &EnvReturnSelf },
            { "base64_decode", &EnvBase64Decode },
            { "loadstring_c", &EnvLoadString },
            { "load_c", &EnvLoadString },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec", Regs);
        LOGF("TaskScheduler", "engine: env v3 registered (identity/closures/base64decode)");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: RegisterEngineEnvironmentV3 threw 0x%lX", GetExceptionCode());
    }
}

static int __cdecl EnvSetClipboard(lua_State* L)
{
    try
    {
        const std::string Text = EngineArgString(L, 1);
        const int Len = MultiByteToWideChar(CP_UTF8, 0, Text.c_str(), static_cast<int>(Text.size()), nullptr, 0);
        std::wstring Wide(static_cast<size_t>(Len), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, Text.c_str(), static_cast<int>(Text.size()), Wide.data(), Len);
        if (OpenClipboard(nullptr))
        {
            EmptyClipboard();
            const size_t Bytes = (Wide.size() + 1) * sizeof(wchar_t);
            HGLOBAL Memory = GlobalAlloc(GMEM_MOVEABLE, Bytes);
            if (Memory)
            {
                void* Dest = GlobalLock(Memory);
                if (Dest)
                {
                    memcpy(Dest, Wide.c_str(), Bytes);
                    GlobalUnlock(Memory);
                    SetClipboardData(CF_UNICODETEXT, Memory);
                }
            }
            CloseClipboard();
        }
    }
    catch (...) {}
    return 0;
}

static int __cdecl EnvGetClipboard(lua_State* L)
{
    std::string Text;
    try
    {
        if (OpenClipboard(nullptr))
        {
            HANDLE Data = GetClipboardData(CF_UNICODETEXT);
            if (Data)
            {
                const auto* Wide = static_cast<const wchar_t*>(GlobalLock(Data));
                if (Wide)
                {
                    const int Len = WideCharToMultiByte(CP_UTF8, 0, Wide, -1, nullptr, 0, nullptr, nullptr);
                    if (Len > 1)
                    {
                        Text.resize(static_cast<size_t>(Len - 1));
                        WideCharToMultiByte(CP_UTF8, 0, Wide, -1, Text.data(), Len, nullptr, nullptr);
                    }
                    GlobalUnlock(Data);
                }
            }
            CloseClipboard();
        }
    }
    catch (...) {}
    EnginePushString(L, Text);
    return 1;
}

static int __cdecl EnvIsRbxActive(lua_State* L)
{
    bool Active = false;
    __try
    {
        HWND Foreground = GetForegroundWindow();
        DWORD Pid = 0;
        GetWindowThreadProcessId(Foreground, &Pid);
        Active = Pid == GetCurrentProcessId();
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { Active = false; }
    EnginePushBoolRaw(L, Active);
    return 1;
}

static std::string WinHttpRequest(const std::string& Method, const std::string& Url, const std::string& Body, const std::string& Headers, int& OutStatus, std::string& OutHeaders)
{
    std::string Result;
    OutStatus = 0;
    std::wstring WUrl(Url.begin(), Url.end());
    URL_COMPONENTS Components = {};
    Components.dwStructSize = sizeof(Components);
    Components.dwHostNameLength = static_cast<DWORD>(-1);
    Components.dwUrlPathLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(WUrl.c_str(), 0, 0, &Components))
        return Result;
    std::wstring Host(Components.lpszHostName, Components.dwHostNameLength);
    std::wstring Path(Components.lpszUrlPath, Components.dwUrlPathLength);
    if (Components.dwExtraInfoLength)
        Path.append(Components.lpszExtraInfo, Components.dwExtraInfoLength);
    const bool Https = Components.nScheme == INTERNET_SCHEME_HTTPS;
    HINTERNET Session = WinHttpOpen(L"Lunar/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!Session)
        return Result;
    WinHttpSetTimeouts(Session, 5000, 5000, 5000, 5000);
    HINTERNET Connect = WinHttpConnect(Session, Host.c_str(), Components.nPort, 0);
    if (Connect)
    {
        std::wstring WMethod(Method.begin(), Method.end());
        HINTERNET Request = WinHttpOpenRequest(Connect, WMethod.c_str(), Path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, Https ? WINHTTP_FLAG_SECURE : 0);
        if (Request)
        {
            std::string HeaderBlock = Headers;
            std::wstring WHeaders(HeaderBlock.begin(), HeaderBlock.end());
            const void* BodyData = Body.empty() ? WINHTTP_NO_REQUEST_DATA : Body.data();
            const DWORD BodySize = static_cast<DWORD>(Body.size());
            if (WinHttpSendRequest(Request, Headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : WHeaders.c_str(), Headers.empty() ? 0 : static_cast<DWORD>(-1), const_cast<void*>(BodyData), BodySize, BodySize, 0) &&
                WinHttpReceiveResponse(Request, nullptr))
            {
                DWORD Status = 0;
                DWORD StatusSize = sizeof(Status);
                WinHttpQueryHeaders(Request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &Status, &StatusSize, WINHTTP_NO_HEADER_INDEX);
                OutStatus = static_cast<int>(Status);
                DWORD HeaderSize = 0;
                WinHttpQueryHeaders(Request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &HeaderSize, WINHTTP_NO_HEADER_INDEX);
                if (HeaderSize)
                {
                    std::wstring RawHeaders(HeaderSize / sizeof(wchar_t), L'\0');
                    if (WinHttpQueryHeaders(Request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, RawHeaders.data(), &HeaderSize, WINHTTP_NO_HEADER_INDEX))
                    {
                        const int Utf8Size = WideCharToMultiByte(CP_UTF8, 0, RawHeaders.c_str(), -1, nullptr, 0, nullptr, nullptr);
                        if (Utf8Size > 1)
                        {
                            std::string Converted(static_cast<size_t>(Utf8Size - 1), '\0');
                            WideCharToMultiByte(CP_UTF8, 0, RawHeaders.c_str(), -1, Converted.data(), Utf8Size, nullptr, nullptr);
                            OutHeaders = Converted;
                        }
                    }
                }
                DWORD Available = 0;
                do
                {
                    Available = 0;
                    if (!WinHttpQueryDataAvailable(Request, &Available) || Available == 0)
                        break;
                    std::string Chunk(Available, '\0');
                    DWORD Read = 0;
                    if (!WinHttpReadData(Request, Chunk.data(), Available, &Read) || Read == 0)
                        break;
                    Result.append(Chunk.data(), Read);
                } while (Available > 0);
            }
            WinHttpCloseHandle(Request);
        }
        WinHttpCloseHandle(Connect);
    }
    WinHttpCloseHandle(Session);
    return Result;
}

static int __cdecl EnvHttpRequest(lua_State* L)
{
    try
    {
        const std::string Method = EngineArgString(L, 1);
        const std::string Url = EngineArgString(L, 2);
        const std::string Body = EngineArgString(L, 3);
        const std::string Headers = EngineArgString(L, 4);
        int Status = 0;
        std::string OutHeaders;
        const std::string Response = WinHttpRequest(Method.empty() ? "GET" : Method, Url, Body, Headers, Status, OutHeaders);
        EnginePushInt(L, Status);
        EnginePushString(L, Response);
        EnginePushString(L, OutHeaders);
        return 3;
    }
    catch (...)
    {
        EnginePushInt(L, 0);
        EnginePushString(L, "");
        EnginePushString(L, "");
        return 3;
    }
}

static int __cdecl EnvHttpRequestRaw(lua_State* L)
{
    return EnvHttpRequest(L);
}

static void RegisterEngineEnvironmentV4(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "setclipboard", &EnvSetClipboard },
            { "toclipboard", &EnvSetClipboard },
            { "getclipboard", &EnvGetClipboard },
            { "isrbxactive", &EnvIsRbxActive },
            { "http_request", &EnvHttpRequestRaw },
            { "httprequest", &EnvHttpRequestRaw },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec2", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr)) + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16; // exec2
        LOGF("TaskScheduler", "engine: env v4 registered (clipboard/http_request)");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: RegisterEngineEnvironmentV4 threw 0x%lX", GetExceptionCode());
    }
}

static int __cdecl EnvListFilesRaw(lua_State* L)
{
    std::string Out;
    try
    {
        const std::string Path = EngineArgString(L, 1);
        std::error_code Ec;
        for (const auto& Entry : std::filesystem::directory_iterator(Path, Ec))
        {
            if (!Out.empty())
                Out.push_back('\n');
            Out += Entry.path().filename().string();
            if (Entry.is_directory(Ec))
                Out.push_back('/');
        }
    }
    catch (...) {}
    EnginePushString(L, Out);
    return 1;
}

static int __cdecl EnvDelFile(lua_State* L)
{
    bool Ok = false;
    try { Ok = std::filesystem::remove(EngineArgString(L, 1)); } catch (...) { Ok = false; }
    EnginePushBoolRaw(L, Ok);
    return 1;
}

static int __cdecl EnvDelFolder(lua_State* L)
{
    bool Ok = false;
    try { Ok = std::filesystem::remove_all(EngineArgString(L, 1)) > 0; } catch (...) { Ok = false; }
    EnginePushBoolRaw(L, Ok);
    return 1;
}

static int __cdecl EnvAppendFile(lua_State* L)
{
    bool Ok = false;
    try
    {
        std::ofstream Out(EngineArgString(L, 1), std::ios::binary | std::ios::app);
        if (Out)
        {
            const std::string Data = EngineArgString(L, 2);
            Out.write(Data.data(), static_cast<std::streamsize>(Data.size()));
            Ok = true;
        }
    }
    catch (...) { Ok = false; }
    EnginePushBoolRaw(L, Ok);
    return 1;
}

static int __cdecl EnvFileSize(lua_State* L)
{
    long long Size = -1;
    try { Size = static_cast<long long>(std::filesystem::file_size(EngineArgString(L, 1))); } catch (...) { Size = -1; }
    EnginePushInt(L, static_cast<int>(Size));
    return 1;
}

static int __cdecl EnvRandomString(lua_State* L)
{
    try
    {
        const int Len = 32;
        std::string Out;
        for (int I = 0; I < Len; ++I)
            Out.push_back(static_cast<char>('a' + (rand() % 26)));
        EnginePushString(L, Out);
    }
    catch (...) { EnginePushNilRaw(L); }
    return 1;
}

static void RegisterEngineEnvironmentV5(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "listfiles_raw", &EnvListFilesRaw },
            { "delfile", &EnvDelFile },
            { "delfolder", &EnvDelFolder },
            { "appendfile", &EnvAppendFile },
            { "getfilesize", &EnvFileSize },
            { "randomstring", &EnvRandomString },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec3", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr)) + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16; // exec3
        LOGF("TaskScheduler", "engine: env v5 registered (fs extras/random)");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: RegisterEngineEnvironmentV5 threw 0x%lX", GetExceptionCode());
    }
}

static void RegisterEngineEnvironmentV6(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "replaceclosure", &EnvReturnSelf },
            { "newlclosure", &EnvReturnSelf },
            { "cloneclosure", &EnvReturnSelf },
            { "restorefunction", &EnvReturnSelf },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec4", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr)) + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16; // exec4
        LOGF("TaskScheduler", "engine: env v6 registered (closure identities)");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: RegisterEngineEnvironmentV6 threw 0x%lX", GetExceptionCode());
    }
}

extern "C" void RegisterSignalsBridge(lua_State* L);
extern "C" void RegisterWSBridge(lua_State* L);
extern "C" void RegisterDrawingBridge(lua_State* L);
extern "C" void RegisterGCBridge(lua_State* L);
extern "C" void RegisterClosureBridge(lua_State* L);

#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")

static std::string RandomBase64Bytes(int Count)
{
    std::string Buffer(static_cast<size_t>(Count), '\0');
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(Buffer.data()), static_cast<ULONG>(Buffer.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        return {};
    return Base64Encode(Buffer);
}

static std::string Sha256Raw(const std::string& Data)
{
    BCRYPT_ALG_HANDLE Alg = nullptr;
    std::string Out;
    if (BCryptOpenAlgorithmProvider(&Alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
        return Out;
    BCRYPT_HASH_HANDLE Hash = nullptr;
    if (BCryptCreateHash(Alg, &Hash, nullptr, 0, nullptr, 0, 0) == 0)
    {
        if (BCryptHashData(Hash, reinterpret_cast<PUCHAR>(const_cast<char*>(Data.data())), static_cast<ULONG>(Data.size()), 0) == 0)
        {
            unsigned char Digest[32]{};
            if (BCryptFinishHash(Hash, Digest, sizeof(Digest), 0) == 0)
                Out.assign(reinterpret_cast<char*>(Digest), sizeof(Digest));
        }
        BCryptDestroyHash(Hash);
    }
    BCryptCloseAlgorithmProvider(Alg, 0);
    return Out;
}

static bool AesCbc(bool Encrypt, const std::string& Data, const std::string& KeyB64, const std::string& IvB64,
                   std::string& OutB64, std::string& OutIvB64)
{
    std::string Key = Base64Decode(KeyB64);
    if (Key.size() != 16 && Key.size() != 24 && Key.size() != 32)
        Key = Sha256Raw(KeyB64);
    std::string Iv = Base64Decode(IvB64);
    if (Iv.empty())
    {
        std::string RawIv(16, '\0');
        if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(RawIv.data()), 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
            return false;
        Iv = RawIv;
    }
    else if (Iv.size() != 16)
    {
        Iv = Sha256Raw(IvB64).substr(0, 16);
    }
    OutIvB64 = Base64Encode(Iv);
    if (Key.empty() || Iv.size() != 16)
        return false;

    BCRYPT_ALG_HANDLE Alg = nullptr;
    const NTSTATUS OpenStatus = BCryptOpenAlgorithmProvider(&Alg, BCRYPT_AES_ALGORITHM, nullptr, 0);
    if (OpenStatus != 0)
        return false;
    bool Ok = false;
    BCRYPT_KEY_HANDLE KeyHandle = nullptr;
    if (BCryptSetProperty(Alg, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_CBC)),
                          static_cast<ULONG>(sizeof(BCRYPT_CHAIN_MODE_CBC)), 0) == 0 &&
        BCryptGenerateSymmetricKey(Alg, &KeyHandle, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(Key.data())),
                                   static_cast<ULONG>(Key.size()), 0) == 0)
    {
        const std::string InputBytes = Encrypt ? Data : Base64Decode(Data);
        if (!Encrypt && InputBytes.empty())
            return false;
        std::vector<unsigned char> In(InputBytes.begin(), InputBytes.end());
        std::vector<unsigned char> IvCopy(Iv.begin(), Iv.end());
        if (Encrypt)
        {
            const unsigned char Pad = static_cast<unsigned char>(16 - (In.size() % 16));
            In.insert(In.end(), Pad, Pad);
        }
        if (In.empty() || (In.size() % 16) != 0)
            return false;
        std::vector<unsigned char> Out(In.size() + 16);
        ULONG OutLen = 0;
        NTSTATUS Status = Encrypt
            ? BCryptEncrypt(KeyHandle, In.data(), static_cast<ULONG>(In.size()), nullptr, IvCopy.data(), static_cast<ULONG>(IvCopy.size()),
                            Out.data(), static_cast<ULONG>(Out.size()), &OutLen, 0)
            : BCryptDecrypt(KeyHandle, In.data(), static_cast<ULONG>(In.size()), nullptr, IvCopy.data(), static_cast<ULONG>(IvCopy.size()),
                            Out.data(), static_cast<ULONG>(Out.size()), &OutLen, 0);
        if (Status == 0)
        {
            Out.resize(OutLen);
            if (!Encrypt && !Out.empty())
            {
                const unsigned char Pad = Out.back();
                if (Pad >= 1 && Pad <= 16 && Out.size() >= Pad)
                    Out.resize(Out.size() - Pad);
            }
            OutB64 = Encrypt ? Base64Encode(std::string(Out.begin(), Out.end()))
                              : std::string(Out.begin(), Out.end());
            Ok = true;
        }
        BCryptDestroyKey(KeyHandle);
    }
    BCryptCloseAlgorithmProvider(Alg, 0);
    return Ok;
}

static std::string HashHex(const std::string& Algorithm, const std::string& Data)
{
    LPCWSTR AlgId = BCRYPT_SHA256_ALGORITHM;
    if (Algorithm == "sha1" || Algorithm == "SHA1")
        AlgId = BCRYPT_SHA1_ALGORITHM;
    else if (Algorithm == "md5" || Algorithm == "MD5")
        AlgId = BCRYPT_MD5_ALGORITHM;

    BCRYPT_ALG_HANDLE Alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&Alg, AlgId, nullptr, 0) != 0)
        return {};
    std::string Hex;
    DWORD HashLen = 0, Result = 0;
    if (BCryptGetProperty(Alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&HashLen), sizeof(HashLen), &Result, 0) == 0)
    {
        BCRYPT_HASH_HANDLE Hash = nullptr;
        if (BCryptCreateHash(Alg, &Hash, nullptr, 0, nullptr, 0, 0) == 0)
        {
            if (BCryptHashData(Hash, reinterpret_cast<PUCHAR>(const_cast<char*>(Data.data())), static_cast<ULONG>(Data.size()), 0) == 0)
            {
                std::vector<unsigned char> Digest(HashLen);
                if (BCryptFinishHash(Hash, Digest.data(), HashLen, 0) == 0)
                {
                    char Byte[4] = {};
                    for (unsigned char C : Digest)
                    {
                        sprintf_s(Byte, "%02x", C);
                        Hex += Byte;
                    }
                }
            }
            BCryptDestroyHash(Hash);
        }
    }
    BCryptCloseAlgorithmProvider(Alg, 0);
    return Hex;
}

static int __cdecl EnvGenerateKey(lua_State* L)
{
    EnginePushString(L, RandomBase64Bytes(32));
    return 1;
}

static int __cdecl EnvGenerateBytes(lua_State* L)
{
    const int Count = EngineArgInteger(L, 1, 32);
    EnginePushString(L, RandomBase64Bytes(Count > 0 && Count <= 4096 ? Count : 32));
    return 1;
}

static int __cdecl EnvCryptEncrypt(lua_State* L)
{
    std::string Cipher, Iv;
    const bool Ok = AesCbc(true, EngineArgString(L, 1), EngineArgString(L, 2), EngineArgString(L, 3), Cipher, Iv);
    if (!Ok)
    {
        EnginePushNilRaw(L);
        return 1;
    }
    EnginePushString(L, Cipher);
    EnginePushString(L, Iv);
    return 2;
}

static int __cdecl EnvCryptDecrypt(lua_State* L)
{
    std::string Plain, Iv;
    const bool Ok = AesCbc(false, EngineArgString(L, 1), EngineArgString(L, 2), EngineArgString(L, 3), Plain, Iv);
    EnginePushString(L, Ok ? Plain : "");
    return 1;
}

static int __cdecl EnvCryptHash(lua_State* L)
{
    EnginePushString(L, HashHex(EngineArgString(L, 2), EngineArgString(L, 1)));
    return 1;
}

static void RegisterEngineEnvironmentV7(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "generatekey", &EnvGenerateKey },
            { "generatebytes", &EnvGenerateBytes },
            { "encrypt", &EnvCryptEncrypt },
            { "decrypt", &EnvCryptDecrypt },
            { "hash", &EnvCryptHash },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "crypt", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr)) + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16; // crypt
        LOGF("TaskScheduler", "engine: crypt bridge registered (aes-cbc, key/bytes, hash)");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: crypt bridge threw 0x%lX", GetExceptionCode());
    }
}

static void SendMouseButton(bool Down, bool Right)
{
    INPUT Input = {};
    Input.type = INPUT_MOUSE;
    Input.mi.dwFlags = Down ? (Right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN)
                            : (Right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP);
    SendInput(1, &Input, sizeof(Input));
}

static int __cdecl EnvMouse1Click(lua_State* L)
{
    SendMouseButton(true, false);
    SendMouseButton(false, false);
    return 0;
}

static int __cdecl EnvMouse1Press(lua_State* L) { SendMouseButton(true, false); return 0; }
static int __cdecl EnvMouse1Release(lua_State* L) { SendMouseButton(false, false); return 0; }
static int __cdecl EnvMouse2Click(lua_State* L) { SendMouseButton(true, true); SendMouseButton(false, true); return 0; }
static int __cdecl EnvMouse2Press(lua_State* L) { SendMouseButton(true, true); return 0; }
static int __cdecl EnvMouse2Release(lua_State* L) { SendMouseButton(false, true); return 0; }

static int __cdecl EnvMouseMoveAbs(lua_State* L)
{
    char X[64] = {}, Y[64] = {};
    try { X[0] = 0; } catch (...) {}
    const std::string Xs = EngineArgString(L, 1);
    const std::string Ys = EngineArgString(L, 2);
    (void)X; (void)Y;
    const long Xv = Xs.empty() ? 0 : strtol(Xs.c_str(), nullptr, 10);
    const long Yv = Ys.empty() ? 0 : strtol(Ys.c_str(), nullptr, 10);
    SetCursorPos(static_cast<int>(Xv), static_cast<int>(Yv));
    return 0;
}

static int __cdecl EnvMouseMoveRel(lua_State* L)
{
    POINT Cursor;
    GetCursorPos(&Cursor);
    const std::string Xs = EngineArgString(L, 1);
    const std::string Ys = EngineArgString(L, 2);
    const long Xv = Xs.empty() ? 0 : strtol(Xs.c_str(), nullptr, 10);
    const long Yv = Ys.empty() ? 0 : strtol(Ys.c_str(), nullptr, 10);
    SetCursorPos(Cursor.x + static_cast<int>(Xv), Cursor.y + static_cast<int>(Yv));
    return 0;
}

static int __cdecl EnvMouseScroll(lua_State* L)
{
    const std::string Amount = EngineArgString(L, 1);
    const long Wheel = Amount.empty() ? 0 : strtol(Amount.c_str(), nullptr, 10);
    INPUT Input = {};
    Input.type = INPUT_MOUSE;
    Input.mi.dwFlags = MOUSEEVENTF_WHEEL;
    Input.mi.mouseData = static_cast<DWORD>(-Wheel * WHEEL_DELTA);
    SendInput(1, &Input, sizeof(Input));
    return 0;
}

static void RegisterEngineEnvironmentV8(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "mouse1click", &EnvMouse1Click },
            { "mouse1press", &EnvMouse1Press },
            { "mouse1release", &EnvMouse1Release },
            { "mouse2click", &EnvMouse2Click },
            { "mouse2press", &EnvMouse2Press },
            { "mouse2release", &EnvMouse2Release },
            { "mousemoveabs", &EnvMouseMoveAbs },
            { "mousemoverel", &EnvMouseMoveRel },
            { "mousescroll", &EnvMouseScroll },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec5", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr)) + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16; // exec5
        LOGF("TaskScheduler", "engine: input bridge registered (mouse)");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: input bridge threw 0x%lX", GetExceptionCode());
    }
}


static int __cdecl EnvLoadStringReal(lua_State* L)
{
    try
    {
        const std::string Source = EngineArgString(L, 1);
        if (Source.size() >= 4)
        {
            const unsigned char* Head = reinterpret_cast<const unsigned char*>(Source.data());
            const bool LuaBytecode = Source.size() >= 4 && Head[0] == 0x1B && Head[1] == 'L' && Head[2] == 'u' && Head[3] == 'a';
            const bool EngineMagic = Head[0] == 0x52 && Head[1] == 0x7A && Head[2] == 0x10 && Head[3] == 0x4A;
            if (LuaBytecode || EngineMagic)
            {
                EnginePushNilRaw(L);
                EnginePushString(L, "loadstring: precompiled bytecode is not supported");
                return 2;
            }
        }
        {
            PatchBytecodeAuth();
            static const unsigned char kMagicD[8] = { 0x52, 0x7A, 0x10, 0x4A, 0x5B, 0x32, 0x09, 0xE0 };
            std::string ContainerD;
            ContainerD.assign(reinterpret_cast<const char*>(kMagicD), 8);
            ContainerD += Execution::CompileScript(Source);
            struct BlobPairD { const char* Data; unsigned long long Size; } BlobD{ ContainerD.data(), ContainerD.size() };
            auto* CallerBytes = reinterpret_cast<unsigned char*>(L);
            const auto TopBefore = *reinterpret_cast<unsigned long long*>(CallerBytes + 0x80);
            const int DirectStatus = WrapperPOD(L, static_cast<void*>(&BlobD), "=engine");
            LOGF("TaskScheduler", "loadstring: direct caller attempt status=%d source=%zu", DirectStatus, Source.size());
            if (DirectStatus == LUA_OK)
            {
                const auto CallerTop = *reinterpret_cast<unsigned long long*>(CallerBytes + 0x80);
                if (CallerTop >= 16 && *reinterpret_cast<unsigned int*>(CallerTop - 4) == 7)
                    return 1;
            }
            *reinterpret_cast<unsigned long long*>(CallerBytes + 0x80) = TopBefore;
        }
        if (L != static_cast<lua_State*>(Shared::RobloxState))
        {
            EnginePushNilRaw(L);
            EnginePushString(L, "loadstring failed on the current thread");
            return 2;
        }
        auto Base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        using CreateThreadFn = void*(__fastcall*)(void*, lua_State*);
        using XMoveFn = void(__cdecl*)(lua_State*, lua_State*, int);
        lua_State* Parent = static_cast<lua_State*>(Shared::RobloxState);
        if (!Parent)
            Parent = L;
        unsigned long long Handle[2] = { 0, 0 };
        if (!reinterpret_cast<CreateThreadFn>(Base + 0x41D73E0)(Handle, Parent) || !Handle[0])
        {
            EnginePushNilRaw(L);
            return 1;
        }
        auto* L2 = *reinterpret_cast<lua_State**>(reinterpret_cast<unsigned char*>(Handle[0]) + 0x28);
        if (!L2)
        {
            EnginePushNilRaw(L);
            return 1;
        }
        auto* Lp = reinterpret_cast<unsigned char*>(L2);
        const auto Ctx = *reinterpret_cast<unsigned long long*>(Lp + 0x48);
        if (Ctx)
        {
            *reinterpret_cast<unsigned long long*>(Ctx + 0x48) = ~0ull;
            *reinterpret_cast<unsigned int*>(Ctx + 0x30) = 2;
        }
        PatchBytecodeAuth();
        static const unsigned char kMagic[8] = { 0x52, 0x7A, 0x10, 0x4A, 0x5B, 0x32, 0x09, 0xE0 };
        std::string Container;
        Container.assign(reinterpret_cast<const char*>(kMagic), 8);
        Container += Execution::CompileScript(Source);
        struct BlobPair { const char* Data; unsigned long long Size; } Blob{ Container.data(), Container.size() };
        const int Status = WrapperPOD(L2, static_cast<void*>(&Blob), "=engine");
        LOGF("TaskScheduler", "loadstring: source=%zu bytecode=%zu status=%d", Source.size(), Container.size(), Status);
        if (Status != LUA_OK)
        {
            EnginePushNilRaw(L);
            EnginePushString(L, "loadstring compile failed");
            return 2;
        }
        const auto Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
        const auto Tag = *reinterpret_cast<unsigned int*>(Top - 4);
        if (Tag != 7)
        {
            EnginePushNilRaw(L);
            return 1;
        }
        reinterpret_cast<XMoveFn>(Base + 0x254C110)(L2, L, 1);
        return 1;
    }
    catch (...)
    {
        EnginePushNilRaw(L);
        return 1;
    }
}

static void RegisterEngineEnvironmentV9(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "loadstring", &EnvLoadStringReal },
            { "load", &EnvLoadStringReal },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec6", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
        LOGF("TaskScheduler", "engine: real loadstring registered (compiler + factory thread + xmove)");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: loadstring bridge threw 0x%lX", GetExceptionCode());
    }
}

static int __cdecl EnvHttpGetChunks(lua_State* L)
{
    try
    {
        const std::string Url = EngineArgString(L, 1);
        if (Url.empty())
            return 0;
        const std::string Body = WinHttpGet(Url);
        const size_t ChunkSize = 480;
        int Count = 0;
        for (size_t Offset = 0; Offset < Body.size() && Count < 2000; Offset += ChunkSize)
        {
            EnginePushString(L, Body.substr(Offset, ChunkSize));
            ++Count;
        }
        return Count;
    }
    catch (...)
    {
        return 0;
    }
}

static void RegisterEngineEnvironmentV10(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "HttpGetRaw", &EnvHttpGetChunks },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec7", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
        LOGF("TaskScheduler", "engine: HttpGetRaw chunked pusher registered");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: HttpGetRaw registration threw 0x%lX", GetExceptionCode());
    }
}

static std::string MachineGuidString()
{
    char buffer[256]{};
    DWORD size = sizeof(buffer);
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", "MachineGuid", RRF_RT_REG_SZ, nullptr, buffer, &size) == ERROR_SUCCESS)
        return std::string(buffer);
    return std::string();
}

static std::string HwidString()
{
    const std::string Guid = MachineGuidString();
    const std::string Hex = HashHex("sha256", Guid);
    return Hex.empty() ? std::string("unknown") : Hex;
}

static int __cdecl EnvGetHwid(lua_State* L)
{
    EnginePushString(L, HwidString());
    return 1;
}

static int __cdecl EnvGetDeviceId(lua_State* L)
{
    EnginePushString(L, MachineGuidString());
    return 1;
}

static int __cdecl EnvClosureAddress(lua_State* L)
{
    const auto Closure = EngineArgClosure(L, 1);
    using PushLight = void(__cdecl*)(lua_State*, void*);
    reinterpret_cast<PushLight>(EngineBase() + 0x254CE10)(L, reinterpret_cast<void*>(Closure));
    return 1;
}

static int __cdecl EnvCheckClosure(lua_State* L)
{
    EnginePushBoolRaw(L, EngineArgClosure(L, 1) == EngineArgClosure(L, 2));
    return 1;
}

static int __cdecl EnvClosureInfo(lua_State* L)
{
    const auto Closure = EngineArgClosure(L, 1);
    if (Closure)
    {
        const unsigned char IsC = *reinterpret_cast<unsigned char*>(Closure + 0x06);
        EnginePushBoolRaw(L, IsC != 0);
        EnginePushInt(L, static_cast<int>(*reinterpret_cast<unsigned char*>(Closure + 0x04)));
    }
    else
    {
        EnginePushBoolRaw(L, false);
        EnginePushInt(L, 0);
    }
    return 2;
}

static int __cdecl EnvCryptDigest(lua_State* L)
{
    EnginePushString(L, HashHex(EngineArgString(L, 2), EngineArgString(L, 1)));
    return 1;
}

static void RegisterEngineEnvironmentV11(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "gethwid", &EnvGetHwid },
            { "getdeviceid", &EnvGetDeviceId },
            { "getclientid", &EnvGetHwid },
            { "closureaddress", &EnvClosureAddress },
            { "checkclosure", &EnvCheckClosure },
            { "getclosureinfo", &EnvClosureInfo },
            { "digest", &EnvCryptDigest },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec8", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
        LOGF("TaskScheduler", "engine: identification/closure helpers registered");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: v11 registration threw 0x%lX", GetExceptionCode());
    }
}

static int __cdecl EnvUpvalueCount(lua_State* L)
{
    const auto Closure = EngineArgClosure(L, 1);
    int Count = 0;
    if (Closure)
    {
        const unsigned char IsC = *reinterpret_cast<unsigned char*>(Closure + 0x06);
        if (IsC)
            Count = *reinterpret_cast<unsigned char*>(Closure + 0x04);
        else
        {
            const auto Proto = *reinterpret_cast<unsigned long long*>(Closure + 0x18);
            if (Proto)
                Count = *reinterpret_cast<unsigned char*>(Proto + 0x07);
        }
    }
    EnginePushInt(L, Count);
    return 1;
}

static int __cdecl EnvConstantCount(lua_State* L)
{
    const auto Closure = EngineArgClosure(L, 1);
    int Count = 0;
    if (Closure)
    {
        const unsigned char IsC = *reinterpret_cast<unsigned char*>(Closure + 0x06);
        if (!IsC)
        {
            const auto Proto = *reinterpret_cast<unsigned long long*>(Closure + 0x18);
            if (Proto)
                Count = *reinterpret_cast<int*>(Proto + 0xB8);
        }
    }
    EnginePushInt(L, Count);
    return 1;
}

static void RegisterEngineEnvironmentV12(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "getupvaluecount", &EnvUpvalueCount },
            { "getconstantcount", &EnvConstantCount },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec9", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
        LOGF("TaskScheduler", "engine: debug count helpers registered");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: v12 registration threw 0x%lX", GetExceptionCode());
    }
}

static int __cdecl EnvUnlockTable(lua_State* L)
{
    __try
    {
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        const auto Base = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
        if (Base)
        {
            const auto Slot = Base;
            const unsigned int Tag = *reinterpret_cast<unsigned int*>(Slot + 0x0C);
            if (Tag == 6)
            {
                const auto Table = *reinterpret_cast<unsigned long long*>(Slot);
                if (Table)
                    *reinterpret_cast<unsigned char*>(Table + 0x05) = 0;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return 0;
}

static void RegisterEngineEnvironmentV13(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "unlocktable", &EnvUnlockTable },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec10", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
        LOGF("TaskScheduler", "engine: unlocktable registered");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: v13 registration threw 0x%lX", GetExceptionCode());
    }
}

static int __cdecl EnvReadFileChunks(lua_State* L)
{
    try
    {
        const std::string Path = EngineArgString(L, 1);
        std::ifstream In(Path, std::ios::binary);
        if (!In)
            return 0;
        std::string Data((std::istreambuf_iterator<char>(In)), std::istreambuf_iterator<char>());
        const size_t ChunkSize = 480;
        int Count = 0;
        for (size_t Offset = 0; Offset < Data.size() && Count < 2000; Offset += ChunkSize)
        {
            EnginePushString(L, Data.substr(Offset, ChunkSize));
            ++Count;
        }
        return Count;
    }
    catch (...)
    {
        return 0;
    }
}

static void RegisterEngineEnvironmentV14(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "readfile_raw", &EnvReadFileChunks },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec11", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
        LOGF("TaskScheduler", "engine: readfile_raw chunked pusher registered");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        LOGF("TaskScheduler", "engine: v14 registration threw 0x%lX", GetExceptionCode());
    }
}

static int __cdecl EnvTableFlag(lua_State* L)
{
    __try
    {
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        const auto Base = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
        if (Base && *reinterpret_cast<unsigned int*>(Base + 0x0C) == 6)
        {
            const auto Table = *reinterpret_cast<unsigned long long*>(Base);
            const int Readonly = EngineArgInteger(L, 2, 1);
            if (Table)
                *reinterpret_cast<unsigned char*>(Table + 0x05) = Readonly != 0 ? 1 : 0;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return 1;
}

static void RegisterEngineEnvironmentV15(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "tableflag", &EnvTableFlag },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec12", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static int __cdecl EnvGetThreadIdentity(lua_State* L)
{
    unsigned int Identity = 0;
    __try
    {
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        const auto Ctx = *reinterpret_cast<unsigned long long*>(Lp + 0x48);
        if (Ctx)
            Identity = *reinterpret_cast<unsigned int*>(Ctx + 0x30);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    EnginePushInt(L, static_cast<int>(Identity));
    return 1;
}

static int __cdecl EnvSetThreadIdentity(lua_State* L)
{
    const int Level = EngineArgInteger(L, 1, 2);
    __try
    {
        auto* Lp = reinterpret_cast<unsigned char*>(L);
        const auto Ctx = *reinterpret_cast<unsigned long long*>(Lp + 0x48);
        if (Ctx)
        {
            *reinterpret_cast<unsigned int*>(Ctx + 0x30) = static_cast<unsigned int>(Level);
            *reinterpret_cast<unsigned long long*>(Ctx + 0x48) = ~0ull;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return 0;
}

static int __cdecl EnvGetIdentityNative(lua_State* L)
{
    return EnvGetThreadIdentity(L);
}

static void RegisterEngineEnvironmentV16(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "isrbxactive", &EnvIsRbxActive },
            { "isgameactive", &EnvIsRbxActive },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec13b", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
        LOGF("TaskScheduler", "engine: isrbxactive registered");
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void RegisterEngineEnvironmentV18(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "crypt_encrypt_raw", &EnvCryptEncrypt },
            { "crypt_decrypt_raw", &EnvCryptDecrypt },
            { "crypt_generatebytes_raw", &EnvGenerateBytes },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec15", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
        LOGF("TaskScheduler", "engine: crypt raw natives registered");
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void RegisterEngineEnvironmentV17(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "getthreadidentity_native", &EnvGetThreadIdentity },
            { "getidentity_native", &EnvGetIdentityNative },
            { "setthreadidentity_native", &EnvSetThreadIdentity },
            { "setidentity_native", &EnvSetThreadIdentity },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec14", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

namespace
{
    std::mutex g_RenderQueueMutex;
    std::string g_RenderQueuedSource;
    bool g_RenderQueued = false;
}

extern "C" __declspec(dllexport) void LunarQueueRenderScript(const char* Source, size_t Length)
{
    if (!Source || Length == 0)
        return;
    std::lock_guard<std::mutex> Lock(g_RenderQueueMutex);
    g_RenderQueuedSource.assign(Source, Length);
    g_RenderQueued = true;
    LOGF("TaskScheduler", "render-queue: queued %zu bytes", Length);
}

extern "C" __declspec(dllexport) void* LunarGetRobloxState()
{
    return Shared::RobloxState;
}

extern "C" __declspec(dllexport) void LunarRunRenderScript(void* State)
{
    auto* L = static_cast<lua_State*>(State);
    if (!L)
        return;
    std::string Source;
    {
        std::lock_guard<std::mutex> Lock(g_RenderQueueMutex);
        if (!g_RenderQueued)
            return;
        g_RenderQueued = false;
        Source = g_RenderQueuedSource;
        g_RenderQueuedSource.clear();
    }
    LOGF("TaskScheduler", "render-queue: executing %zu bytes", Source.size());
    try
    {
        PatchBytecodeAuth();
        static const unsigned char kMagic[8] = { 0x52, 0x7A, 0x10, 0x4A, 0x5B, 0x32, 0x09, 0xE0 };
        std::string Container;
        Container.assign(reinterpret_cast<const char*>(kMagic), 8);
        Container += Execution::CompileScript(Source);
        struct BlobPair { const char* Data; unsigned long long Size; } Blob{ Container.data(), Container.size() };
        const int Status = WrapperPOD(L, static_cast<void*>(&Blob), "=render");
        LOGF("TaskScheduler", "render-queue: load status=%d", Status);
        if (Status == LUA_OK)
        {
            using PCallFn = int(__cdecl*)(lua_State*, int, int, int);
            const int CallStatus = reinterpret_cast<PCallFn>(EngineBase() + 0x254DA60)(L, 0, 0, 0);
            LOGF("TaskScheduler", "render-queue: call status=%d", CallStatus);
            if (CallStatus != LUA_OK)
            {
                auto* Lp = reinterpret_cast<unsigned char*>(L);
                const auto Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
                if (Top >= 16 && *reinterpret_cast<unsigned int*>(Top - 4) == 5)
                {
                    const auto Data = *reinterpret_cast<unsigned long long*>(Top - 16 + 0x18);
                    const auto Length = *reinterpret_cast<unsigned int*>(Top - 16 + 0x14);
                    std::string Message(reinterpret_cast<const char*>(Data), Length > 512 ? 512 : Length);
                    LOGF("TaskScheduler", "render-queue: error %s", Message.c_str());
                }
                *reinterpret_cast<unsigned long long*>(Lp + 0x80) = Top >= 16 ? Top - 16 : Top;
            }
        }
    }
    catch (...)
    {
        LOGF("TaskScheduler", "render-queue: threw");
    }
}

static int __cdecl EnvRenderExec(lua_State* L)
{
    const std::string Source = EngineArgString(L, 1);
    if (!Source.empty())
        LunarQueueRenderScript(Source.data(), Source.size());
    EnginePushBoolRaw(L, true);
    return 1;
}

static void RegisterEngineEnvironmentV19(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "render_exec", &EnvRenderExec },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec16", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static int __cdecl EnvStackDiag(lua_State* L)
{
    char Out[1024] = {};
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    const auto Ci = *reinterpret_cast<unsigned long long*>(Lp + 0x58);
    const auto Base = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
    const auto Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    const auto Stack = *reinterpret_cast<unsigned long long*>(Lp + 0x70);
    int Used = snprintf(Out, sizeof(Out), "ci=%llX Lbase=%llX Ltop=%llX stack=%llX | ", Ci, Base, Top, Stack);
    for (int i = 0; i < 8; ++i)
    {
        const auto V = Ci ? *reinterpret_cast<unsigned long long*>(Ci + i * 8) : 0ull;
        Used += snprintf(Out + Used, sizeof(Out) - Used, "+%02X=%llX ", i * 8, V);
        if (Used > 900) break;
    }
    EnginePushString(L, Out);
    return 1;
}

static void RegisterEngineEnvironmentV20(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "stackdiag", &EnvStackDiag },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec17", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static unsigned long long StackFrameBase(lua_State* L, int level)
{
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    auto Ci = *reinterpret_cast<unsigned long long*>(Lp + 0x58);
    int Seen = 0;
    for (int Guard = 0; Guard < 64 && Ci; ++Guard)
    {
        Ci = *reinterpret_cast<unsigned long long*>(Ci + 0x18);
        if (!Ci)
            return 0;
        const auto Base = *reinterpret_cast<unsigned long long*>(Ci + 0x10);
        if (!Base)
            continue;
        ++Seen;
        if (Seen >= level)
            return Base;
    }
    return 0;
}

static int __cdecl EnvGetStackSlot(lua_State* L)
{
    const int Level = EngineArgInteger(L, 1, 1);
    const int Index = EngineArgInteger(L, 2, 1);
    const auto Base = StackFrameBase(L, Level);
    if (!Base || Index <= 0)
    {
        EnginePushNilRaw(L);
        return 1;
    }
    EnginePushString(L, "");
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    const auto Slot = Base + static_cast<unsigned long long>(Index - 1) * 16;
    const auto Top = *reinterpret_cast<unsigned long long*>(Lp + 0x80);
    memcpy(reinterpret_cast<void*>(Top - 16), reinterpret_cast<void*>(Slot), 16);
    return 1;
}

static int __cdecl EnvSetStackSlot(lua_State* L)
{
    const int Level = EngineArgInteger(L, 1, 1);
    const int Index = EngineArgInteger(L, 2, 1);
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    const auto ArgBase = *reinterpret_cast<unsigned long long*>(Lp + 0x78);
    const auto ValueSlot = ArgBase + 2 * 16;
    const auto Frame = StackFrameBase(L, Level);
    if (Frame && Index > 0)
    {
        const auto Dest = Frame + static_cast<unsigned long long>(Index - 1) * 16;
        memcpy(reinterpret_cast<void*>(Dest), reinterpret_cast<void*>(ValueSlot), 16);
    }
    return 0;
}

static void RegisterEngineEnvironmentV21(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "stack_get_slot", &EnvGetStackSlot },
            { "stack_set_slot", &EnvSetStackSlot },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec18", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static int __cdecl EnvStackAddr(lua_State* L)
{
    const int Level = EngineArgInteger(L, 1, 1);
    const auto Base = StackFrameBase(L, Level);
    char Out[128] = {};
    snprintf(Out, sizeof(Out), "base=%llX slot=%llX", Base, Base ? Base + 0 : 0ull);
    EnginePushString(L, Out);
    return 1;
}

static void RegisterEngineEnvironmentV22(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "stack_addr", &EnvStackAddr },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec19", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static int __cdecl EnvStackTags(lua_State* L)
{
    const int Level = EngineArgInteger(L, 1, 1);
    const auto Base = StackFrameBase(L, Level);
    auto* Lp = reinterpret_cast<unsigned char*>(L);
    const auto Ci = *reinterpret_cast<unsigned long long*>(Lp + 0x58);
    const auto CiBase = Ci ? *reinterpret_cast<unsigned long long*>(Ci + 0x10) : 0ull;
    char Out[256] = {};
    int Used = snprintf(Out, sizeof(Out), "base=%llX cibase=%llX tags=", Base, CiBase);
    for (int i = 0; i < 2 && Base && Used < 200; ++i)
        Used += snprintf(Out + Used, sizeof(Out) - Used, "%X,", *reinterpret_cast<unsigned int*>(Base + i * 16 + 0x0C));
    EnginePushString(L, Out);
    return 1;
}

static void RegisterEngineEnvironmentV23(lua_State* L)
{
    __try
    {
        EngineLuaLReg Regs[] = {
            { "stack_tags", &EnvStackTags },
            { nullptr, nullptr }
        };
        using RegFn = void(__cdecl*)(lua_State*, const char*, const EngineLuaLReg*);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, "exec20", Regs);
        EnginePushGlobals(L);
        reinterpret_cast<RegFn>(EngineBase() + 0x255FF60)(L, nullptr, Regs);
        *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(L) + 0x80) -= 16;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static bool TryMinimalDirect(lua_State* MainThread)
{
    if (!MainThread)
        return false;
    char ModulePath[MAX_PATH] = {};
    HMODULE Self = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCSTR>(&TryMinimalDirect), &Self) || !Self)
        return false;
    GetModuleFileNameA(Self, ModulePath, MAX_PATH);
    const std::filesystem::path Dir = std::filesystem::path(ModulePath).parent_path();
    if (!std::filesystem::exists(Dir / "minimode.txt"))
        return false;

    if (g_minimalInitialized.exchange(true))
        return true;
    Shared::MinimalMode = true;
    EngineCapabilityStamp = !std::filesystem::exists(Dir / "nostamp.txt");
    EngineUseDefer = std::filesystem::exists(Dir / "defer.txt");
    EngineUseThread = std::filesystem::exists(Dir / "thread.txt");
    EngineUseScriptThread = std::filesystem::exists(Dir / "scriptthread.txt");
    EngineUseResume = std::filesystem::exists(Dir / "resume.txt");
    EngineUseGameThread = std::filesystem::exists(Dir / "gamethead.txt");
    Shared::OpcodeEncodeDisabled = std::filesystem::exists(Dir / "noencode.txt");
    Shared::RawOpcodeDirection = std::filesystem::exists(Dir / "rawdir.txt");
    Shared::UseCallOp = std::filesystem::exists(Dir / "callop.txt");
    Shared::NoExec = std::filesystem::exists(Dir / "noexec.txt");
    LOGF("TaskScheduler", "init: MINIMAL DIRECT MODE (no thread, engine load + our pcall)");
    std::string Boot = "print('MINI_BOOT_OK')";
    {
        FILE* BF = nullptr;
        const std::string BootPath = (Dir / "boot.txt").string();
        if (fopen_s(&BF, BootPath.c_str(), "rb") == 0 && BF)
        {
            char Buf[8192] = {};
            const size_t Got = fread(Buf, 1, sizeof(Buf) - 1, BF);
            fclose(BF);
            if (Got)
            {
                Boot.assign(Buf, Got);
                LOGF("TaskScheduler", "minimal: boot override %zu bytes", Boot.size());
            }
        }
    }
    {
        std::lock_guard<std::mutex> Lock(Shared::ExecutionRequestsMutex);
        if (!Shared::ExecutionRequests.empty())
        {
            Boot = std::move(Shared::ExecutionRequests.front());
            Shared::ExecutionRequests.erase(Shared::ExecutionRequests.begin());
        }
    }
    Shared::RobloxState = MainThread;
    g_RealScriptContext = task_scheduler::GetScriptContext(Shared::LastDataModel);
    if (std::filesystem::exists(Dir / "alpen.txt"))
    {
        Shared::RobloxState = MainThread;
        EngineVmMode = true;
        EngineVmThread = MainThread;
        const bool Ok = TryAlpenStyleExecution(MainThread, Boot);
        LOGF("TaskScheduler", "alpen: boot ok=%d", Ok ? 1 : 0);
        return true;
    }
    if (EngineUseGameThread)
    {
        Shared::RobloxState = MainThread;
        InstallParallelWriteBypass();
        EngineVmMode = true;
        EngineVmThread = MainThread;
        const bool Hooked = InstallGameThreadExecutor();
        LOGF("TaskScheduler", "game-thread: hook=%d, queueing boot", Hooked ? 1 : 0);
        task_scheduler::RequestExecution(Boot);
        StartRequestPoller();
        return true;
    }
    if (EngineUseScriptThread)
    {
        InstallParallelWriteBypass();
        EngineVmMode = true;
        EngineVmThread = MainThread;
        StartRequestPoller();
        const bool Ok = RunOnScriptThread(MainThread, Boot);
        LOGF("TaskScheduler", "engine-script: boot ok=%d", Ok ? 1 : 0);
        return true;
    }
    if (EngineUseThread)
    {
        InstallParallelWriteBypass();
        {
            auto* MainBytes = reinterpret_cast<unsigned char*>(MainThread);
            const auto MainCtx = *reinterpret_cast<unsigned long long*>(MainBytes + 0x48);
            if (MainCtx)
            {
                auto* MainMask = reinterpret_cast<unsigned long long*>(MainCtx + 0x48);
                *MainMask |= 0x400100000ull;
                LOGF("TaskScheduler", "engine-thread: main ctx mask=0x%llX", *MainMask);
            }
        }
        EngineVmMode = true;
        lua_State* ThreadParent = MainThread;
        {
            const auto MainGlobal = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(MainThread) + 0x68);
            InstallThreadSecurityHook(MainThread);
            EnableClientHttp();
            if (std::filesystem::exists(Dir / "engineenv.txt"))
            {
                RegisterEngineEnvironment(MainThread);
                RegisterEngineEnvironmentV2(MainThread);
                RegisterEngineEnvironmentV3(MainThread);
                RegisterEngineEnvironmentV4(MainThread);
                RegisterEngineEnvironmentV5(MainThread);
                RegisterEngineEnvironmentV6(MainThread);
                RegisterSignalsBridge(MainThread);
                RegisterWSBridge(MainThread);
                RegisterDrawingBridge(MainThread);
                RegisterGCBridge(MainThread);
                RegisterEngineEnvironmentV7(MainThread);
                RegisterEngineEnvironmentV8(MainThread);
                RegisterEngineEnvironmentV9(MainThread);
                RegisterEngineEnvironmentV10(MainThread);
                RegisterEngineEnvironmentV11(MainThread);
                RegisterEngineEnvironmentV12(MainThread);
                RegisterEngineEnvironmentV13(MainThread);
                RegisterEngineEnvironmentV14(MainThread);
                RegisterEngineEnvironmentV15(MainThread);
                RegisterEngineEnvironmentV16(MainThread);
                RegisterEngineEnvironmentV18(MainThread);
                RegisterEngineEnvironmentV19(MainThread);
                RegisterEngineEnvironmentV20(MainThread);
                RegisterEngineEnvironmentV21(MainThread);
                RegisterEngineEnvironmentV22(MainThread);
                RegisterEngineEnvironmentV23(MainThread);
                EnginePushGlobals(MainThread);
                RegisterClosureBridge(MainThread);
                {
                    const auto DataModel = task_scheduler::GetDataModel();
                    if (DataModel)
                    {
                        *reinterpret_cast<int*>(DataModel + 0xA44) = 1;
                        LOGF("TaskScheduler", "engine: datamodel identity flag set (dm=0x%llX)", DataModel);
                    }
                }
                {
                    const auto Gt = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(MainThread) + 0x50);
                    if (Gt)
                    {
                        *reinterpret_cast<unsigned char*>(Gt + 0x05) = 0;
                        LOGF("TaskScheduler", "engine: globals table readonly cleared (gt=0x%llX)", Gt);
                    }
                }
                *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(MainThread) + 0x80) -= 16;
            }
            ForceHttpEnabledOnServices();
            OverrideCapsResolver();
            LOGF("TaskScheduler", "engine-thread: self valid=%d main=0x%llX global=0x%llX sc=0x%llX",
                 ValidEngineState(reinterpret_cast<unsigned long long>(MainThread), MainGlobal) ? 1 : 0,
                 reinterpret_cast<unsigned long long>(MainThread), MainGlobal, g_RealScriptContext);
            lua_State* RobloxLs = FindRobloxLuaState(g_RealScriptContext, MainGlobal);
            if (RobloxLs)
            {
                LOGF("TaskScheduler", "engine-thread: RobloxLs=0x%llX sc=0x%llX", RobloxLs, g_RealScriptContext);
                ThreadParent = RobloxLs;
            }
            else
            {
                LOGF("TaskScheduler", "engine-thread: RobloxLs not found, using main state");
            }
        }
        EngineVmThread = ThreadParent;
        StartRequestPoller();
        const bool Ok = RunOnEngineThread(ThreadParent, Boot);
        LOGF("TaskScheduler", "engine-thread: boot ok=%d", Ok ? 1 : 0);
        return true;
    }
    LOGF("TaskScheduler", "minimal: ScriptContext=0x%llX", g_RealScriptContext);
    std::string Bytecode = Execution::CompileScript(Boot);
    LOGF("TaskScheduler", "minimal: compiled %zu bytes encdis=%d rawdir=%d", Bytecode.size(),
         Shared::OpcodeEncodeDisabled ? 1 : 0, Shared::RawOpcodeDirection ? 1 : 0);
    {
        const unsigned char* BB = reinterpret_cast<const unsigned char*>(Bytecode.data());
        for (size_t Off = 0; Off < Bytecode.size() && Off < 128; Off += 24)
        {
            const size_t N = (Bytecode.size() - Off < 24) ? (Bytecode.size() - Off) : 24;
            char Line[256] = {};
            int Pos = 0;
            for (size_t I = 0; I < N; ++I)
                Pos += _snprintf_s(Line + Pos, sizeof(Line) - Pos, _TRUNCATE, "%02X ", BB[Off + I]);
            LOGF("TaskScheduler", "minimal: blob[%zu] %s", Off, Line);
        }
    }
    lua_State* Target = MainThread;
    lua_State* Picked = std::filesystem::exists(Dir / "mainonly.txt") ? nullptr : PickEngineThread(MainThread);
    if (Picked)
    {
        Target = Picked;
        LOGF("TaskScheduler", "minimal: using engine thread 0x%llX", reinterpret_cast<unsigned long long>(Target));
    }
    else
    {
        LOGF("TaskScheduler", "minimal: no engine thread found, staying on main");
    }
    {
        {
            const auto* Q = reinterpret_cast<const unsigned long long*>(Target);
            for (int Row = 0; Row < 8; ++Row)
            {
                LOGF("TaskScheduler", "minimal: lua_State+%02X = %016llX %016llX %016llX %016llX",
                     Row * 0x20, Q[Row * 4], Q[Row * 4 + 1], Q[Row * 4 + 2], Q[Row * 4 + 3]);
            }
            for (int Row = 8; Row < 10; ++Row)
            {
                LOGF("TaskScheduler", "minimal: lua_State+%02X = %016llX %016llX %016llX %016llX",
                     Row * 0x20, Q[Row * 4], Q[Row * 4 + 1], Q[Row * 4 + 2], Q[Row * 4 + 3]);
            }
        }
        EngineVmMode = true;
        EngineVmThread = Target;
        StartRequestPoller();
        InspectAllThreadClosures(Target);
        if (!std::filesystem::exists(Dir / "nouserdata.txt"))
        {
            CraftThreadUserdata(Target);
            ForceIdentityTLS(8);
        }
        const auto Before = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(Target) + 0x80);
        const int EngineStatus = EngineLoadSourcePOD(Target, Boot.c_str());
        const auto After = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(Target) + 0x80);
        unsigned int T = 0;
        if (After > Before)
            T = *reinterpret_cast<unsigned int*>(After - 4);
        LOGF("TaskScheduler", "minimal: engine source load status=%d top type=%u", EngineStatus, T);
        if (T == 5)
        {
            const auto Str = *reinterpret_cast<unsigned long long*>(After - 16);
            if (Str)
            {
                const auto Len = *reinterpret_cast<unsigned int*>(Str + 0x14);
                const auto Data = reinterpret_cast<const char*>(Str + 0x18);
                if (Len < 200)
                    LOGF("TaskScheduler", "minimal: engine source error: %.*s", static_cast<int>(Len), Data);
            }
        }
        if (T == 7)
        {
            EngineCall(Target);
            return true;
        }
    }
    if (LoadSource(Target, Boot))
    {
        if (!Shared::NoExec)
            EngineCall(Target);
    }
    else if (LoadDirect(Target, Bytecode))
    {
        const auto TopNow = *reinterpret_cast<unsigned long long*>(reinterpret_cast<unsigned char*>(Target) + 0x80);
        if (TopNow >= 16)
        {
            const auto Cl = *reinterpret_cast<unsigned long long*>(TopNow - 16);
            const auto P = Cl ? *reinterpret_cast<unsigned long long*>(Cl + 0x18) : 0;
            LOGF("TaskScheduler", "minimal: loaded closure=0x%llX proto=0x%llX noexec=%d callop=%d",
                 Cl, P, Shared::NoExec ? 1 : 0, Shared::UseCallOp ? 1 : 0);
            if (P && std::filesystem::exists(Dir / "capsproto.txt"))
                SetProtoCapsPOD(reinterpret_cast<void*>(static_cast<uintptr_t>(P)));
        }
        if (!Shared::NoExec)
            EngineCall(Target);
    }
    return true;
}

static bool InitializeGameImpl()
{
	if (Shared::IsInitializedOnGame)
		return true;

	uintptr_t ScriptContext =
		task_scheduler::GetScriptContext(Shared::LastDataModel);
	LOGF("TaskScheduler", "init: LastDataModel=0x%llX ScriptContext=0x%llX",
         static_cast<unsigned long long>(Shared::LastDataModel),
         static_cast<unsigned long long>(ScriptContext));

	if (!ScriptContext)
		return false;
	lua_State* MainThread = nullptr;
	__try { MainThread = GetLuaStateForInstance(ScriptContext); }
	__except (EXCEPTION_EXECUTE_HANDLER) { LOGF("TaskScheduler", "init: getlua threw"); return false; }
	LOGF("TaskScheduler", "init: LuaState=0x%llX", reinterpret_cast<unsigned long long>(MainThread));

	if (!MainThread)
		return false;

	if (TryIsolatedVm(MainThread))
	{
		Shared::IsInitializedOnGame = true;
		return true;
	}

	if (TryOurVmMode(MainThread))
	{
		Shared::IsInitializedOnGame = true;
		return true;
	}

	if (TryMinimalDirect(MainThread))
	{
		Shared::IsInitializedOnGame = true;
		return true;
	}

	// Engine load+defer path is parked until TaskDefer is verified; the patched
	// lua_State layout now lets our own VM do lua_newthread + luau_load safely.

	Shared::RobloxState = MainThread;

	Shared::RobloxState = reinterpret_cast<lua_State*>(MainThread);
	if (!Shared::RobloxState)
		return false;

	__try
	{
		LOGF("TaskScheduler", "init: lua_gettop(main)=%d", lua_gettop(MainThread));
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		LOGF("TaskScheduler", "init: lua_gettop threw 0x%lX", GetExceptionCode());
		return false;
	}

	__try
	{
		Shared::ExploitThread = lua_newthread(Shared::RobloxState);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		LOGF("TaskScheduler", "init: lua_newthread threw 0x%lX", GetExceptionCode());
		return false;
	}
	LOGF("TaskScheduler", "init: ExploitThread=0x%llX", reinterpret_cast<unsigned long long>(Shared::ExploitThread));
	if (!Shared::ExploitThread)
		return false;

	// the hooks must recognise this thread even when ExtraSpace lookups fail
	Shared::ExecutorThreads.insert(Shared::ExploitThread);

	if (TryMinimalMode(Shared::ExploitThread))
	{
		Shared::IsInitializedOnGame = true;
		return true;
	}

	luaL_sandboxthread(Shared::ExploitThread);
	LOGF("TaskScheduler", "init: sandboxed thread");
	Environment->initalizeEnvironment(Shared::ExploitThread);
	LOGF("TaskScheduler", "init: environment initialized");

	Shared::IsInitializedOnGame = true;

	return true;
}

static bool InitializeGame()
{
	__try
	{
		return InitializeGameImpl();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		Shared::IsInitializedOnGame = false;
		Shared::RobloxState = nullptr;
		Shared::ExploitThread = nullptr;
		return false;
	}
}

static bool ExecuteGameImpl()
{
	std::vector<std::string> Pending;
	static int s_execLogs = 0;

	{
		std::lock_guard<std::mutex> lock(Shared::ExecutionRequestsMutex);

		if (Shared::ExploitThread && !Shared::ExecutionRequests.empty())
		{
			Pending.reserve(Shared::ExecutionRequests.size());

			for (std::string& Script : Shared::ExecutionRequests)
				Pending.emplace_back(std::move(Script));

			Shared::ExecutionRequests.clear();
		}
	}

	if (!Pending.empty() && s_execLogs < 8)
	{
		LOGF("TaskScheduler", "execute: pending=%zu", Pending.size());
		++s_execLogs;
	}

	for (std::string& Script : Pending)
	{
		if (Script.empty())
			continue;
		if (Shared::MinimalMode)
			RunDirectScript(Shared::RobloxState, Script);
		else
			Execution::ExecuteScript(Shared::ExploitThread, std::move(Script));
	}

	Raknet::ProcessCallbacks(Shared::ExploitThread);
	Yielding::RunYield();
	return true;
}

static bool ExecuteGame()
{
	__try
	{
		return ExecuteGameImpl();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return false;
	}
}

// ══════════════════════════════════════════════════════════════════════════════
// stepHook — WHSJ vtable[8] replacement
// ══════════════════════════════════════════════════════════════════════════════

static uintptr_t stepHook(uintptr_t Job, uintptr_t Stats)
{
	if (!Shared::OriginalStepFunction)
		return 0;

	if (Shared::JobStepLocked)
		return Shared::OriginalStepFunction(Job, Stats);

	if (!Shared::IsInitializedOnGame)
	{
		if (!InitializeGame())
			return Shared::OriginalStepFunction(Job, Stats);
	}
	else if (!ExecuteGame())
	{
		return Shared::OriginalStepFunction(Job, Stats);
	}

	return Shared::OriginalStepFunction(Job, Stats);
}

// ══════════════════════════════════════════════════════════════════════════════
// TeleportHandler — Anetia's WHSJ hook pattern, pasted 1:1
// ══════════════════════════════════════════════════════════════════════════════

void task_scheduler::TeleportHandler()
{
	Shared::IsInitializedOnGame = false;
	Reset();

	uintptr_t DataModel = task_scheduler::GetDataModel();

	if (GetGameLoaded(DataModel) == 15) {
		while (GetGameLoaded(task_scheduler::GetDataModel()) == 15) {
			Sleep(100);
		}
	}

	if (!Shared::LastDataModel || Shared::LastDataModel != task_scheduler::GetDataModel()) {
		Shared::LastDataModel = task_scheduler::GetDataModel();
	}

	// Wait for this game's WHSJ inside a single stack frame. This used to
	// recurse once per retry, which overflowed the stack whenever a game
	// switch delayed the job - that was the crash on switching games.
	uintptr_t GameWHSJ = 0;
	for (int Attempt = 0; Attempt < 400 && !GameWHSJ; ++Attempt)
	{
		uintptr_t CurrentDataModel = task_scheduler::GetDataModel();
		if (CurrentDataModel && CurrentDataModel != Shared::LastDataModel)
		{
			std::thread(&task_scheduler::TeleportHandler).detach();
			return;
		}

		GameWHSJ = task_scheduler::GetJobByTypeName(("WaitingHybridScriptsJob(Default;Ugc)"));
		if (!GameWHSJ || !CheckMemory(GameWHSJ))
		{
			GameWHSJ = 0;
			Sleep(50);
		}
	}

	if (!GameWHSJ)
		return;

	Shared::LastWaitingHybridScriptsJob = GameWHSJ;

	// Rebuild the hooked vtable from the job we are about to patch. The old
	// code built it once and reused it forever, so after a switch the new
	// job ran with the previous game's virtual slots / step function - random
	// crashes while switching games. Skipped when this job is already ours
	// so OriginalStepFunction can never be captured from stepHook itself.
	uintptr_t* JobVTable = *reinterpret_cast<uintptr_t**>(GameWHSJ);
	if (JobVTable != Shared::HybridJobVtable)
	{
		if (!Shared::HybridJobVtable)
			Shared::HybridJobVtable = new uintptr_t[9];

		memcpy(Shared::HybridJobVtable, JobVTable, sizeof(uintptr_t) * 9);

		Shared::OriginalStepFunction = reinterpret_cast<Shared::JobStep_t>(JobVTable[8]);
		Shared::HybridJobVtable[8] = reinterpret_cast<uintptr_t>(&stepHook);
	}

	Shared::JobStepLocked = false;

	*reinterpret_cast<uintptr_t**>(Shared::LastWaitingHybridScriptsJob) = static_cast<uintptr_t*>(Shared::HybridJobVtable);

	while (true)
	{
		uintptr_t currentDatamodel = task_scheduler::GetDataModel();

		// a null DataModel during the switch is not a game change yet - reading
		// GameLoaded from it (or spinning on half-torn state) used to stall here
		if (currentDatamodel && currentDatamodel != Shared::LastDataModel &&
			GetGameLoaded(currentDatamodel) >= 15)
		{
			std::thread(&task_scheduler::TeleportHandler).detach();
			break;
		}

		Sleep(10);
	}
}

// ══════════════════════════════════════════════════════════════════════════════
// Execution Queue
// ══════════════════════════════════════════════════════════════════════════════

void task_scheduler::RequestExecution(std::string Script)
{
	std::lock_guard<std::mutex> lock(Shared::ExecutionRequestsMutex);
	Shared::ExecutionRequests.push_back(Script);
}

// ══════════════════════════════════════════════════════════════════════════════
// GetJobByTypeName — iterates scheduler job list
// ══════════════════════════════════════════════════════════════════════════════

uintptr_t task_scheduler::GetJobByTypeName(const std::string& TypeName)
{
	uintptr_t task_scheduler =
		*reinterpret_cast<uintptr_t*>(
			Offsets::Scheduler::TaskScheduler
			);

	if (!task_scheduler)
		return 0;

	uintptr_t JobsStart =
		*reinterpret_cast<uintptr_t*>(
			task_scheduler + Offsets::Scheduler::JobStart
			);

	uintptr_t JobsEnd =
		*reinterpret_cast<uintptr_t*>(
			task_scheduler +
			Offsets::Scheduler::JobStart +
			sizeof(uintptr_t)
			);

	if (!JobsStart || !JobsEnd || JobsStart >= JobsEnd)
		return 0;

	const size_t nameLen = TypeName.size();
	if (nameLen == 0 || nameLen >= 0x100)
		return 0;


	static constexpr uintptr_t kNameOffsets[] = { 0x18, 0xF8, 0x118 };

	for (uintptr_t Current = JobsStart;
		Current < JobsEnd;
		Current += 0x10)
	{
		uintptr_t Job =
			*reinterpret_cast<uintptr_t*>(Current);

		if (!Job)
			continue;

		for (uintptr_t off : kNameOffsets)
		{
			if (!CheckMemory(Job + off))
				continue;

			const char* candidate = *reinterpret_cast<const char**>(Job + off);
			if (!candidate)
				continue;

			uintptr_t candAddr = (uintptr_t)candidate;
			if (candAddr < 0x10000 || candAddr > 0x7FFFFFFFFFFF)
				continue;

			if (!CheckMemory(candAddr))
				continue;

			if (memcmp(candidate, TypeName.c_str(), nameLen) == 0)
				return Job;
		}
	}

	return 0;
}