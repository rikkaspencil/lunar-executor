#include "graphics.h"
#include "ui/ui.h"
#include "ui/ui_settings.h"

#include <imgui/addons/imgui_notify.h>


extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

std::unique_ptr<module::core::graphics::c_graphics> graphics = std::make_unique<module::core::graphics::c_graphics>();

float module::core::graphics::c_graphics::dpi_scale = 1.0f;
bool module::core::graphics::c_graphics::show_ui = false;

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

    if (!render_job) return;

    uintptr_t render_view = *reinterpret_cast<uintptr_t*>(render_job + Offsets::Render::RenderJobToRenderView);
    if (!render_view) return;

    uintptr_t device_d3d11 = *reinterpret_cast<uintptr_t*>(render_view + Offsets::Render::RenderViewToRobloxDevice);
    if (!device_d3d11) return;

    swapchain = *reinterpret_cast<IDXGISwapChain**>(device_d3d11 + Offsets::Render::RobloxDeviceToSwapChain);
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

    ImGui_ImplWin32_Init(window_handle);
    ImGui_ImplDX11_Init(d3d11_device, d3d11_devicecontext);

    ImFontConfig cfg;
    cfg.SizePixels = 13.0f * dpi_scale;
    cfg.OversampleH = 1;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;

    io.Fonts->Build();

    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(dpi_scale);

    ui::ui_settings::load_settings();
    ui::ui_settings::apply_style(style, dpi_scale);

    ui::c_ui::initialize();

    return true;
}

HRESULT WINAPI module::core::graphics::c_graphics::hk_present(IDXGISwapChain* swapchain, UINT sync, UINT flags)
{
    static std::once_flag imgui_init;
    std::call_once(imgui_init, []() { graphics->initialize_imgui(); });

    if (!graphics->d3d11_rendertargetview)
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
