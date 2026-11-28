#define NOMINMAX

#include "ui_settings.h"

#include <cstdio>
#include <cstring>
#include <fstream>

#include <nlohmann/json.hpp>

#include <windows.h>

namespace module::core::graphics::ui::ui_settings
{
    static ui_settings_t g_settings;

    ui_settings_t& settings()
    {
        return g_settings;
    }

    std::string module_directory()
    {
        char path[MAX_PATH]{};
        HMODULE module = nullptr;

        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&module_directory), &module) && module)
        {
            GetModuleFileNameA(module, path, MAX_PATH);
        }

        char* slash = strrchr(path, '\\');
        if (slash)
            *slash = '\0';

        return std::string(path);
    }

    static std::string settings_file()
    {
        return module_directory() + ("\\LunarUISettings.json");
    }

    void load_settings()
    {
        std::ifstream file(settings_file(), std::ios::in | std::ios::binary);
        if (!file.is_open())
            return;

        try
        {
            nlohmann::json j;
            file >> j;

            if (j.contains(("animations")))         g_settings.animations = j[("animations")].get<bool>();
            if (j.contains(("watermark")))          g_settings.watermark = j[("watermark")].get<bool>();
            if (j.contains(("show_fps")))           g_settings.show_fps = j[("show_fps")].get<bool>();
            if (j.contains(("ui_keybind")))         g_settings.ui_keybind = j[("ui_keybind")].get<int>();
            if (j.contains(("ui_enabled")))         g_settings.ui_enabled = j[("ui_enabled")].get<bool>();
            if (j.contains(("output_auto_scroll"))) g_settings.output_auto_scroll = j[("output_auto_scroll")].get<bool>();
            if (j.contains(("confirm_unload")))     g_settings.confirm_unload = j[("confirm_unload")].get<bool>();
            if (j.contains(("confirm_before_run"))) g_settings.confirm_before_run = j[("confirm_before_run")].get<bool>();
            if (j.contains(("auto_clear_console"))) g_settings.auto_clear_console = j[("auto_clear_console")].get<bool>();
            if (j.contains(("show_fps_status")))    g_settings.show_fps_status = j[("show_fps_status")].get<bool>();
            if (j.contains(("window_x")))           g_settings.window_x = j[("window_x")].get<float>();
            if (j.contains(("window_y")))           g_settings.window_y = j[("window_y")].get<float>();
            if (j.contains(("window_w")))           g_settings.window_w = j[("window_w")].get<float>();
            if (j.contains(("window_h")))           g_settings.window_h = j[("window_h")].get<float>();
            if (j.contains(("shell_active_tab")))   g_settings.shell_active_tab = j[("shell_active_tab")].get<int>();
            if (j.contains(("console_ratio")))      g_settings.console_ratio = j[("console_ratio")].get<float>();
            if (j.contains(("font_size")))          g_settings.font_size = j[("font_size")].get<int>();
            if (j.contains(("scripts_autoexec")))   g_settings.scripts_autoexec = j[("scripts_autoexec")].get<bool>();

            if (j.contains(("accent")) && j[("accent")].is_array() && j[("accent")].size() == 4)
            {
                for (int i = 0; i < 4; ++i)
                    g_settings.accent[i] = j[("accent")][i].get<float>();
            }
        }
        catch (...)
        {
        }
    }

    void save_settings()
    {
        try
        {
            nlohmann::json j;
            j[("animations")] = g_settings.animations;
            j[("watermark")] = g_settings.watermark;
            j[("show_fps")] = g_settings.show_fps;
            j[("ui_keybind")] = g_settings.ui_keybind;
            j[("ui_enabled")] = g_settings.ui_enabled;
            j[("output_auto_scroll")] = g_settings.output_auto_scroll;
            j[("confirm_unload")] = g_settings.confirm_unload;
            j[("confirm_before_run")] = g_settings.confirm_before_run;
            j[("auto_clear_console")] = g_settings.auto_clear_console;
            j[("show_fps_status")] = g_settings.show_fps_status;
            j[("window_x")] = g_settings.window_x;
            j[("window_y")] = g_settings.window_y;
            j[("window_w")] = g_settings.window_w;
            j[("window_h")] = g_settings.window_h;
            j[("shell_active_tab")] = g_settings.shell_active_tab;
            j[("console_ratio")] = g_settings.console_ratio;
            j[("font_size")] = g_settings.font_size;
            j[("scripts_autoexec")] = g_settings.scripts_autoexec;
            j[("accent")] = { g_settings.accent[0], g_settings.accent[1], g_settings.accent[2], g_settings.accent[3] };

            std::ofstream file(settings_file(), std::ios::out | std::ios::trunc | std::ios::binary);
            if (file.is_open())
                file << j.dump(4);
        }
        catch (...)
        {
        }
    }

    ImVec4 accent_vec(float alpha, float mul)
    {
        return ImVec4(
            g_settings.accent[0] * mul,
            g_settings.accent[1] * mul,
            g_settings.accent[2] * mul,
            alpha < 0.f ? g_settings.accent[3] : alpha);
    }

    ImU32 accent_u32(float alpha, float mul)
    {
        ImVec4 c = accent_vec(alpha, mul);
        return IM_COL32(
            (int)(c.x * 255.f + 0.5f),
            (int)(c.y * 255.f + 0.5f),
            (int)(c.z * 255.f + 0.5f),
            (int)(c.w * 255.f + 0.5f));
    }

    const keybind_entry_t* keybind_list(int* count)
    {
        static const keybind_entry_t list[] =
        {
            { ("Insert"), 0x2D },
            { ("Home"), 0x24 },
            { ("End"), 0x23 },
            { ("Page Up"), 0x21 },
            { ("Page Down"), 0x22 },
            { ("F1"), 0x70 },
            { ("F2"), 0x71 },
            { ("F3"), 0x72 },
            { ("F4"), 0x73 },
            { ("F5"), 0x74 },
            { ("F6"), 0x75 },
            { ("F7"), 0x76 },
            { ("F8"), 0x77 },
            { ("F9"), 0x78 },
            { ("F10"), 0x79 },
            { ("F11"), 0x7A },
            { ("F12"), 0x7B },
            { ("Left Alt"), 0xA4 },
            { ("Right Alt"), 0xA5 },
            { ("Left Ctrl"), 0xA2 },
            { ("Right Ctrl"), 0xA3 },
        };

        if (count)
            *count = (int)(sizeof(list) / sizeof(list[0]));

        return list;
    }

    void apply_style(ImGuiStyle& style, float dpi_scale)
    {
        const float a = (dpi_scale > 0.f) ? dpi_scale : 1.f;

        // no WindowMinSize override - it used to force every toast to 260x180
        style.WindowMinSize = ImVec2(32.f * a, 32.f * a);

        style.WindowRounding = 8.f * a;
        style.ChildRounding = 6.f * a;
        style.FrameRounding = 5.f * a;
        style.PopupRounding = 6.f * a;
        style.ScrollbarRounding = 6.f * a;
        style.GrabRounding = 4.f * a;
        style.TabRounding = 5.f * a;

        style.WindowTitleAlign = ImVec2(0.5f, 0.5f);
        style.FramePadding = ImVec2(9.f * a, 5.f * a);
        style.FrameBorderSize = 0.f;
        style.WindowBorderSize = 1.f;
        style.ChildBorderSize = 1.f;
        style.PopupBorderSize = 1.f;
        style.WindowPadding = ImVec2(12.f * a, 10.f * a);
        style.ItemSpacing = ImVec2(8.f * a, 6.f * a);
        style.ItemInnerSpacing = ImVec2(6.f * a, 4.f * a);
        style.ScrollbarSize = 11.f * a;
        style.GrabMinSize = 8.f * a;
        style.IndentSpacing = 20.f * a;
        style.ColumnsMinSpacing = 24.f * a;
        style.CellPadding = ImVec2(6.f * a, 4.f * a);

        style.Alpha = 1.0f;
        style.AntiAliasedLines = true;
        style.AntiAliasedFill = true;

        ImVec4* c = style.Colors;
        const ImVec4 accent = accent_vec(1.f);

        // text
        c[ImGuiCol_Text] = ImVec4(0.92f, 0.93f, 0.95f, 1.00f);
        c[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.52f, 0.57f, 1.00f);

        // surfaces - flat neutral dark, accent stays out of it
        c[ImGuiCol_WindowBg] = ImVec4(0.058f, 0.061f, 0.069f, 0.99f);
        c[ImGuiCol_ChildBg] = ImVec4(0.000f, 0.000f, 0.000f, 0.000f);
        c[ImGuiCol_PopupBg] = ImVec4(0.075f, 0.078f, 0.087f, 0.99f);
        c[ImGuiCol_Border] = ImVec4(1.00f, 1.00f, 1.00f, 0.07f);
        c[ImGuiCol_BorderShadow] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);

        // frames / inputs
        c[ImGuiCol_FrameBg] = ImVec4(0.118f, 0.122f, 0.133f, 1.00f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.155f, 0.160f, 0.175f, 1.00f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.185f, 0.190f, 0.207f, 1.00f);

        // title bar
        c[ImGuiCol_TitleBg] = ImVec4(0.070f, 0.073f, 0.081f, 1.00f);
        c[ImGuiCol_TitleBgActive] = ImVec4(0.086f, 0.089f, 0.099f, 1.00f);
        c[ImGuiCol_TitleBgCollapsed] = ImVec4(0.070f, 0.073f, 0.081f, 0.90f);
        c[ImGuiCol_MenuBarBg] = ImVec4(0.075f, 0.078f, 0.087f, 1.00f);

        // scrollbars - neutral, no accent
        c[ImGuiCol_ScrollbarBg] = ImVec4(0.040f, 0.042f, 0.047f, 0.55f);
        c[ImGuiCol_ScrollbarGrab] = ImVec4(0.240f, 0.250f, 0.270f, 1.00f);
        c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.310f, 0.320f, 0.340f, 1.00f);
        c[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.390f, 0.400f, 0.420f, 1.00f);

        // accent only where it means something
        c[ImGuiCol_CheckMark] = accent;
        c[ImGuiCol_SliderGrab] = ImVec4(accent.x, accent.y, accent.z, 0.90f);
        c[ImGuiCol_SliderGrabActive] = accent;

        // buttons - neutral, Execute keeps the accent as the one primary action
        c[ImGuiCol_Button] = ImVec4(0.140f, 0.145f, 0.157f, 1.00f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.185f, 0.191f, 0.207f, 1.00f);
        c[ImGuiCol_ButtonActive] = ImVec4(0.220f, 0.226f, 0.244f, 1.00f);

        c[ImGuiCol_Header] = ImVec4(0.165f, 0.170f, 0.185f, 1.00f);
        c[ImGuiCol_HeaderHovered] = ImVec4(0.205f, 0.211f, 0.228f, 1.00f);
        c[ImGuiCol_HeaderActive] = ImVec4(accent.x, accent.y, accent.z, 0.35f);

        c[ImGuiCol_Separator] = ImVec4(1.00f, 1.00f, 1.00f, 0.07f);
        c[ImGuiCol_SeparatorHovered] = ImVec4(1.00f, 1.00f, 1.00f, 0.15f);
        c[ImGuiCol_SeparatorActive] = ImVec4(accent.x, accent.y, accent.z, 0.60f);

        c[ImGuiCol_ResizeGrip] = ImVec4(1.00f, 1.00f, 1.00f, 0.10f);
        c[ImGuiCol_ResizeGripHovered] = ImVec4(accent.x, accent.y, accent.z, 0.50f);
        c[ImGuiCol_ResizeGripActive] = ImVec4(accent.x, accent.y, accent.z, 0.85f);

        // tabs - neutral pills, active is just lifted, not colored
        c[ImGuiCol_Tab] = ImVec4(0.100f, 0.104f, 0.114f, 1.00f);
        c[ImGuiCol_TabHovered] = ImVec4(0.165f, 0.171f, 0.187f, 1.00f);
        c[ImGuiCol_TabActive] = ImVec4(0.140f, 0.145f, 0.158f, 1.00f);
        c[ImGuiCol_TabUnfocused] = ImVec4(0.078f, 0.081f, 0.089f, 0.97f);
        c[ImGuiCol_TabUnfocusedActive] = ImVec4(0.110f, 0.114f, 0.125f, 1.00f);

        c[ImGuiCol_PlotLines] = ImVec4(accent.x, accent.y, accent.z, 0.85f);
        c[ImGuiCol_PlotLinesHovered] = accent;
        c[ImGuiCol_PlotHistogram] = ImVec4(accent.x, accent.y, accent.z, 0.85f);
        c[ImGuiCol_PlotHistogramHovered] = accent;

        c[ImGuiCol_TableHeaderBg] = ImVec4(0.105f, 0.109f, 0.120f, 1.00f);
        c[ImGuiCol_TableBorderStrong] = ImVec4(1.00f, 1.00f, 1.00f, 0.09f);
        c[ImGuiCol_TableBorderLight] = ImVec4(1.00f, 1.00f, 1.00f, 0.05f);
        c[ImGuiCol_TableRowBg] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
        c[ImGuiCol_TableRowBgAlt] = ImVec4(1.00f, 1.00f, 1.00f, 0.03f);

        c[ImGuiCol_TextSelectedBg] = ImVec4(accent.x, accent.y, accent.z, 0.35f);
        c[ImGuiCol_DragDropTarget] = accent;
        c[ImGuiCol_NavHighlight] = ImVec4(accent.x, accent.y, accent.z, 0.75f);
        c[ImGuiCol_NavWindowingHighlight] = ImVec4(1.00f, 1.00f, 1.00f, 0.70f);
        c[ImGuiCol_NavWindowingDimBg] = ImVec4(0.00f, 0.00f, 0.00f, 0.35f);
        c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.00f, 0.00f, 0.00f, 0.60f);
    }
}
