#include "graphics.h"
#include "ui/ui.h"
#include "ui/ui_settings.h"
#include <RBX/EngineBridge/BridgeSurface.hpp>

#include <imgui/addons/imgui_notify.h>


extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

std::unique_ptr<module::core::graphics::c_graphics> graphics = std::make_unique<module::core::graphics::c_graphics>();

float module::core::graphics::c_graphics::dpi_scale = 1.0f;
bool module::core::graphics::c_graphics::show_ui = false;

#include <string>

namespace
{
    std::string module_dir()
    {
        HMODULE module_handle = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&module_dir), &module_handle);
        char path[MAX_PATH]{};
        GetModuleFileNameA(module_handle, path, MAX_PATH);
        std::string full(path);
        const auto slash = full.find_last_of("\\/");
        return slash == std::string::npos ? std::string() : full.substr(0, slash);
    }

    void gflog(const char* fmt, ...)
    {
        char buffer[512]{};
        va_list args;
        va_start(args, fmt);
        vsnprintf(buffer, sizeof(buffer), fmt, args);
        va_end(args);
        std::string path = module_dir() + "\\graphics-init.log";
        FILE* file = nullptr;
        if (fopen_s(&file, path.c_str(), "a") == 0 && file)
        {
            fprintf(file, "%s\n", buffer);
            fclose(file);
        }
    }

    bool readable(uintptr_t address, size_t size)
    {
        if (address < 0x10000 || address > 0x7FFFFFFFFFFFULL) return false;
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info))) return false;
        if (info.State != MEM_COMMIT) return false;
        if (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
        return reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize >= address + size;
    }

    bool vtable_in(void* object, const char* module_name)
    {
        __try
        {
            if (!object) return false;
            void* vtable = *reinterpret_cast<void**>(object);
            if (!vtable) return false;
            HMODULE module_handle = GetModuleHandleA(module_name);
            if (!module_handle) return false;
            auto base = reinterpret_cast<unsigned char*>(module_handle);
            auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
            auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
            auto address = reinterpret_cast<unsigned char*>(vtable);
            return address >= base && address < base + nt->OptionalHeader.SizeOfImage;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    bool safe_swapchain_desc(IDXGISwapChain* chain, DXGI_SWAP_CHAIN_DESC* desc)
    {
        __try
        {
            return SUCCEEDED(chain->GetDesc(desc)) && desc->OutputWindow != nullptr;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    IDXGISwapChain* scan_process_for_swapchain()
    {
        HMODULE dxgi = GetModuleHandleA("dxgi.dll");
        if (!dxgi) return nullptr;
        auto dxgi_base = reinterpret_cast<unsigned char*>(dxgi);
        auto dxgi_dos = reinterpret_cast<IMAGE_DOS_HEADER*>(dxgi_base);
        auto dxgi_nt = reinterpret_cast<IMAGE_NT_HEADERS*>(dxgi_base + dxgi_dos->e_lfanew);
        const auto dxgi_end = dxgi_base + dxgi_nt->OptionalHeader.SizeOfImage;

        unsigned long long region_count = 0;
        MEMORY_BASIC_INFORMATION info{};
        auto cursor = reinterpret_cast<unsigned char*>(0x10000);
        while (VirtualQuery(cursor, &info, sizeof(info)))
        {
            auto next = static_cast<unsigned char*>(info.BaseAddress) + info.RegionSize;
            const bool readable_region = info.State == MEM_COMMIT &&
                !(info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
                (info.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
            if (readable_region && info.RegionSize >= 8)
            {
                ++region_count;
                const auto* start = reinterpret_cast<unsigned char*>(info.BaseAddress);
                const size_t count = info.RegionSize / 8;
                for (size_t i = 0; i < count; ++i)
                {
                    const auto* slot = reinterpret_cast<const unsigned long long*>(start + i * 8);
                    unsigned long long value = *slot;
                    if (value < 0x10000 || value > 0x7FFFFFFFFFFFULL) continue;
                    auto* object = reinterpret_cast<unsigned char*>(value);
                    if (!readable(reinterpret_cast<uintptr_t>(object), 16)) continue;
                    auto* vtable = *reinterpret_cast<unsigned char**>(object);
                    if (vtable < dxgi_base || vtable >= dxgi_end) continue;
                    auto* chain = reinterpret_cast<IDXGISwapChain*>(object);
                    DXGI_SWAP_CHAIN_DESC desc{};
                    if (safe_swapchain_desc(chain, &desc) && desc.BufferDesc.Width >= 800 && desc.BufferDesc.Height >= 600 && IsWindowVisible(desc.OutputWindow))
                    {
                        gflog("graphics: process scan found swapchain obj=0x%llX %ux%u regions=%llu hwnd=0x%llX fg=0x%llX", value, desc.BufferDesc.Width, desc.BufferDesc.Height, region_count, reinterpret_cast<unsigned long long>(desc.OutputWindow), reinterpret_cast<unsigned long long>(GetForegroundWindow()));
                        return chain;
                    }
                }
            }
            if (next <= cursor) break;
            cursor = next;
        }
        gflog("graphics: process scan exhausted regions=%llu", region_count);
        return nullptr;
    }

    IDXGISwapChain* find_swapchain_heuristic(uintptr_t render_job)
    {
        int views = 0, devices = 0, chains = 0;
        __try
        {
            for (uintptr_t view_off = 0; view_off < 0x600; view_off += 8)
            {
                if (!readable(render_job + view_off, 8)) continue;
                uintptr_t view = *reinterpret_cast<uintptr_t*>(render_job + view_off);
                if (view < 0x10000 || view > 0x7FFFFFFFFFFFULL) continue;
                if (view & 7) continue;
                ++views;
                // direct swapchain scan on the render view
                for (uintptr_t direct_off = 0; direct_off < 0x8000; direct_off += 8)
                {
                    if (!readable(view + direct_off, 8)) continue;
                    uintptr_t direct = *reinterpret_cast<uintptr_t*>(view + direct_off);
                    if (direct < 0x10000 || direct > 0x7FFFFFFFFFFFULL) continue;
                    if (!vtable_in(reinterpret_cast<void*>(direct), "dxgi.dll")) continue;
                    auto* direct_chain = reinterpret_cast<IDXGISwapChain*>(direct);
                    DXGI_SWAP_CHAIN_DESC direct_desc{};
                    if (safe_swapchain_desc(direct_chain, &direct_desc))
                    {
                        gflog("graphics: direct swapchain view_off=0x%llX swapchain_off=0x%llX", view_off, direct_off);
                        return direct_chain;
                    }
                }
                for (uintptr_t dev_off = 0; dev_off < 0x800; dev_off += 8)
                {
                    if (!readable(view + dev_off, 8)) continue;
                    uintptr_t device = *reinterpret_cast<uintptr_t*>(view + dev_off);
                    if (device < 0x10000 || device > 0x7FFFFFFFFFFFULL) continue;
                    if (!vtable_in(reinterpret_cast<void*>(device), "d3d11.dll")) continue;
                    ++devices;
                    for (uintptr_t sc_off = 0; sc_off < 0x20000; sc_off += 8)
                    {
                        if (!readable(device + sc_off, 8)) continue;
                        uintptr_t candidate = *reinterpret_cast<uintptr_t*>(device + sc_off);
                        if (candidate < 0x10000 || candidate > 0x7FFFFFFFFFFFULL) continue;
                        if (!vtable_in(reinterpret_cast<void*>(candidate), "dxgi.dll")) continue;
                        ++chains;
                        auto* chain = reinterpret_cast<IDXGISwapChain*>(candidate);
                        DXGI_SWAP_CHAIN_DESC desc{};
                        if (safe_swapchain_desc(chain, &desc))
                        {
                            gflog("graphics: heuristic view_off=0x%llX device_off=0x%llX swapchain_off=0x%llX", view_off, dev_off, sc_off);
                            return chain;
                        }
                    }
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { gflog("graphics: heuristic fault views=%d devices=%d chains=%d", views, devices, chains); return nullptr; }
        gflog("graphics: heuristic scan views=%d devices=%d chains=%d job=0x%llX dxgi=0x%llX d3d11=0x%llX", views, devices, chains, render_job,
              reinterpret_cast<unsigned long long>(GetModuleHandleA("dxgi.dll")),
              reinterpret_cast<unsigned long long>(GetModuleHandleA("d3d11.dll")));
        return nullptr;
    }

    void load_ui_fonts(float dpi, ImFontConfig* base)
    {
        ImGuiIO& io = ImGui::GetIO();
        const std::string dir = module_dir() + "\\Resources\\fonts";
        const std::string inter = dir + "\\Inter.ttf";
        const std::string mono = dir + "\\JetBrainsMono.ttf";

        ImFontConfig cfg = *base;
        cfg.MergeMode = false;
        if (GetFileAttributesA(inter.c_str()) != INVALID_FILE_ATTRIBUTES)
            io.Fonts->AddFontFromFileTTF(inter.c_str(), 14.0f * dpi, &cfg);
        else
            io.Fonts->AddFontDefault(&cfg);

        ImFontConfig mono_cfg;
        mono_cfg.OversampleH = 1;
        mono_cfg.OversampleV = 1;
        mono_cfg.PixelSnapH = true;
        if (GetFileAttributesA(mono.c_str()) != INVALID_FILE_ATTRIBUTES)
            io.Fonts->AddFontFromFileTTF(mono.c_str(), 13.0f * dpi, &mono_cfg);
    }
}



ID3D11Device* module::core::graphics::c_graphics::get_device()
{
    return graphics->d3d11_device;
}

void module::core::graphics::c_graphics::initialize()
{
    while (true)
    {
        uintptr_t scheduler = *reinterpret_cast<uintptr_t*>(module::update::task_scheduler::pointer);
        if (scheduler)
        {
            uintptr_t start = *reinterpret_cast<uintptr_t*>(scheduler + Offsets::Scheduler::JobStart);
            uintptr_t end = *reinterpret_cast<uintptr_t*>(scheduler + Offsets::Scheduler::JobEnd);
            if (start && end) break;
        }
        Sleep(100);
    }

    uintptr_t scheduler = *reinterpret_cast<uintptr_t*>(module::update::task_scheduler::pointer);
    uintptr_t start = *reinterpret_cast<uintptr_t*>(scheduler + Offsets::Scheduler::JobStart);
    uintptr_t end = *reinterpret_cast<uintptr_t*>(scheduler + Offsets::Scheduler::JobEnd);

    uintptr_t render_job = 0;
    for (uintptr_t job_ptr = start; job_ptr < end; job_ptr += 0x10)
    {
        uintptr_t job_struct = *reinterpret_cast<uintptr_t*>(job_ptr);
        if (!job_struct) continue;

        auto* name_ptr = reinterpret_cast<std::string*>(job_struct + 0x18);
        if (!name_ptr || name_ptr->empty()) continue;

        if (*name_ptr == ("RenderJob"))
        {
            render_job = job_struct;
            break;
        }
    }

    gflog("graphics: render job=%d", render_job ? 1 : 0);
    if (!render_job) return;

    gflog("graphics: job=0x%llX q0=0x%llX q1=0x%llX q2=0x%llX", render_job,
          *reinterpret_cast<unsigned long long*>(render_job),
          *reinterpret_cast<unsigned long long*>(render_job + 8),
          *reinterpret_cast<unsigned long long*>(render_job + 16));
    swapchain = find_swapchain_heuristic(render_job);
    gflog("graphics: heuristic=%d", swapchain ? 1 : 0);
    if (!swapchain)
        swapchain = scan_process_for_swapchain();
    gflog("graphics: swapchain final=%d", swapchain ? 1 : 0);
    uintptr_t render_view = swapchain ? 1 : *reinterpret_cast<uintptr_t*>(render_job + Offsets::Render::RenderJobToRenderView);
    if (!render_view) return;

    uintptr_t device_d3d11 = swapchain ? 1 : *reinterpret_cast<uintptr_t*>(render_view + Offsets::Render::RenderViewToRobloxDevice);
    if (!device_d3d11) return;

    if (!swapchain)
        swapchain = *reinterpret_cast<IDXGISwapChain**>(device_d3d11 + Offsets::Render::RobloxDeviceToSwapChain);
    gflog("graphics: swapchain=%d", swapchain ? 1 : 0);
    if (!swapchain) return;

    DXGI_SWAP_CHAIN_DESC desc;
    if (FAILED(swapchain->GetDesc(&desc))) return;

    window_handle = desc.OutputWindow;

    if (FAILED(swapchain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&d3d11_device)))) return;

    d3d11_device->GetImmediateContext(&d3d11_devicecontext);

    void** orig_vtable = *reinterpret_cast<void***>(swapchain);
    constexpr size_t vtable_size = 18;

    static void** shadow_vtable = nullptr;
    if (!shadow_vtable)
    {
        shadow_vtable = new void* [vtable_size];
        memcpy(shadow_vtable, orig_vtable, sizeof(void*) * vtable_size);
    }

    org_present = reinterpret_cast<present_t>(orig_vtable[8]);
    shadow_vtable[8] = reinterpret_cast<void*>(&hk_present);

    org_resize_buffer = reinterpret_cast<resize_buffer_t>(orig_vtable[13]);
    shadow_vtable[13] = reinterpret_cast<void*>(&hk_resize_buffers);

    *reinterpret_cast<void***>(swapchain) = shadow_vtable;

    org_window_proc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(window_handle, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&hk_wndproc)));

    is_initialized = true;
}

bool module::core::graphics::c_graphics::initialize_imgui()
{
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigDockingWithShift = false;
    io.ConfigDockingTransparentPayload = true;
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;

    HDC hdc = GetDC(window_handle);
    int dpi = GetDeviceCaps(hdc, LOGPIXELSX);
    ReleaseDC(window_handle, hdc);
    dpi_scale = dpi / 96.0f;

    if (!d3d11_rendertargetview)
    {
        ID3D11Texture2D* bb = nullptr;
        if (SUCCEEDED(swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&bb))))
        {
            d3d11_device->CreateRenderTargetView(bb, nullptr, &d3d11_rendertargetview);
            bb->Release();
        }
        else return false;
    }

    const bool dx11_ok = ImGui_ImplDX11_Init(d3d11_device, d3d11_devicecontext);
    ImGui_ImplWin32_Init(window_handle);
    gflog("graphics: device init dev=%d ctx=%d dx11=%d hwnd=0x%llX", d3d11_device ? 1 : 0, d3d11_devicecontext ? 1 : 0, dx11_ok ? 1 : 0,
          reinterpret_cast<unsigned long long>(window_handle));

    ImFontConfig cfg;
    cfg.SizePixels = 13.0f * dpi_scale;
    cfg.OversampleH = 1;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;

    load_ui_fonts(dpi_scale, &cfg);

    io.Fonts->Build();

    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(dpi_scale);

    if (GetFileAttributesA((module_dir() + "\\ui.txt").c_str()) != INVALID_FILE_ATTRIBUTES)
        c_graphics::show_ui = true;

    ui::ui_settings::load_settings();
    ui::ui_settings::apply_style(style, dpi_scale);

    ui::c_ui::initialize();
    gflog("graphics: imgui initialized show_ui=%d", c_graphics::show_ui ? 1 : 0);

    return true;
}

extern "C" void LunarRunRenderScript(void*);
extern "C" void* LunarGetRobloxState(void);

HRESULT WINAPI module::core::graphics::c_graphics::hk_present(IDXGISwapChain* swapchain, UINT sync, UINT flags)
{
    LunarRunRenderScript(LunarGetRobloxState());
    static std::once_flag imgui_init;
    std::call_once(imgui_init, []() { graphics->initialize_imgui(); });

    // flip-model backbuffer refresh: buffer 0 changes every present, a cached RTV draws into a stale buffer
    if (graphics->d3d11_rendertargetview)
    {
        graphics->d3d11_rendertargetview->Release();
        graphics->d3d11_rendertargetview = nullptr;
    }
    {
        ID3D11Texture2D* bb = nullptr;
        if (SUCCEEDED(swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&bb))))
        {
            graphics->d3d11_device->CreateRenderTargetView(bb, nullptr, &graphics->d3d11_rendertargetview);
            bb->Release();
        }
    }


    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
        EngineBridge::RenderDrawing(ImGui::GetBackgroundDrawList());

    ui::c_ui::draw_overlay();

    if (show_ui)
        ui::c_ui::draw();

    ImGui::RenderNotifications();

    ImGui::Render();

    graphics->d3d11_devicecontext->OMSetRenderTargets(1, &graphics->d3d11_rendertargetview, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    return graphics->org_present(swapchain, sync, flags);
}

HRESULT WINAPI module::core::graphics::c_graphics::hk_resize_buffers(IDXGISwapChain* swapchain, UINT buffer_count, UINT width, UINT height, DXGI_FORMAT fmt, UINT flags)
{
    graphics->safe_release(graphics->d3d11_rendertargetview);
    return graphics->org_resize_buffer(swapchain, buffer_count, width, height, fmt, flags);
}

LRESULT CALLBACK module::core::graphics::c_graphics::hk_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (msg == WM_KEYDOWN)
    {
        if (wparam == VK_INSERT || wparam == VK_END || wparam == VK_F2 ||
            wparam == static_cast<WPARAM>(ui::ui_settings::settings().ui_keybind))
        {
            if (ui::ui_settings::settings().ui_enabled)
                show_ui = !show_ui;
        }
    }

    if (msg == WM_DPICHANGED)
    {
        dpi_scale = LOWORD(wparam) / 96.0f;
    }

    if (show_ui && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam))
        return true;

    switch (msg)
    {
    case 522: case 513: case 533: case 514: case 134:
    case 516: case 517: case 258: case 257: case 132:
    case 127: case 255: case 523: case 524: case 793:
        if (show_ui) return true;
        break;
    }

    return CallWindowProc(graphics->org_window_proc, hwnd, msg, wparam, lparam);
}
