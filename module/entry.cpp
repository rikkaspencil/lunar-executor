#include <Utilitys/Utils.hpp>
#include <Utilitys/Globals.hpp>
#include <Utilitys/Log.hpp>
#include <Utilitys/VMP.hpp>
#include <Utilitys/Communication/Communication.hpp>
#include <RBX/task_scheduler/task_scheduler.hpp>
#include <Utilitys/TPHandler.hpp>
#include <Renderer/graphics.h>
#include <RBX/environment/libs/raknet/raknet.hpp>
#include <RBX/offset_guard.hpp>
#include <CrashHandler.hpp>

#include <filesystem>
#include <thread>
#include <windows.h>

void raknetwatcher() {


    uintptr_t RakNet = task_scheduler::GetJobByTypeName("Net Peer Send");

    if (!RakNet) {
        while (true) {

            uintptr_t RakNet = task_scheduler::GetJobByTypeName("Net Peer Send");
            if (RakNet) {
                break;
            }
        }
    }
    Raknet::InitializeHook(RakNet);
    while (true) {

        uintptr_t RakNet = task_scheduler::GetJobByTypeName("Net Peer Send");
        if (!RakNet) {
            std::thread(&raknetwatcher).detach();
            break;
        }
    }
}


void MainThread(HMODULE hModule)
{
    LUNAR_VMP_MUTATION("MainThread");

    // workspace + autoexec live next to this dll (the bin folder) - never in %APPDATA%
    // (the old code made a fresh %APPDATA%\<random10>\workspace on every injection)
    char modulePath[MAX_PATH] = {};
    if (GetModuleFileNameA(hModule, modulePath, MAX_PATH) && modulePath[0] != '\0')
    {
        const auto moduleDir = std::filesystem::path(modulePath).parent_path();
        Shared::module_folder = moduleDir;
        Shared::workspace_folder = moduleDir / ("workspace");
        Shared::autoexecute_folder = moduleDir / ("autoexec");
    }
    else
    {
        Shared::workspace_folder = std::filesystem::path(("workspace"));
        Shared::autoexecute_folder = std::filesystem::path(("autoexec"));
    }

    {
        std::error_code ec;
        if (!std::filesystem::exists(Shared::workspace_folder, ec))
            std::filesystem::create_directories(Shared::workspace_folder, ec);
        if (!std::filesystem::exists(Shared::autoexecute_folder, ec))
            std::filesystem::create_directories(Shared::autoexecute_folder, ec);
    }

    // Validate every resolved offset against the live host image before touching
    // hooks, the task scheduler or the UI. A mismatch logs REFUSE and aborts
    // startup instead of calling into the wrong function.
    if (!OffsetGuard::Initialize())
    {
        LOGF("startup", "REFUSE: offset self-check failed, module left dormant");
        LUNAR_VMP_END();
        return;
    }

    Communication::Initialize();

    TpHandler::Initialize();

    module::core::graphics::graphics->initialize();

    std::thread(raknetwatcher).detach();

    LUNAR_VMP_END();
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD  ul_reason_for_call, LPVOID lpReserved)
{
    if (ul_reason_for_call == DLL_PROCESS_ATTACH)
    {
        // â”€â”€ Anti-debug: immediate check + watchdog thread â”€â”€
   

        DisableThreadLibraryCalls(hModule);

        // creates Logs.log next to Module.dll
  

        CrashHandler::Initialize();

        std::thread(MainThread, hModule).detach();
    }

    return TRUE;
}