#pragma once

#include <string>

#include <imgui/imgui.h>

namespace module::core::graphics::ui::ui_settings
{
    struct ui_settings_t
    {
        float accent[4] = { 0.44f, 0.56f, 1.00f, 1.00f };
        bool  animations = true;
        bool  watermark = true;
        bool  show_fps = true;
        bool  ui_enabled = true;
        int   ui_keybind = 0x2D;         // VK_INSERT
        bool  output_auto_scroll = true;
        bool  confirm_unload = true;

        // Madium shell behaviour (ui/madium_shell.cpp). Persisted under the same
        // LunarUISettings.json so a reload keeps them.
        bool  confirm_before_run = true;   // ask before queueing a script
        bool  auto_clear_console = false;  // clear output on every run
        bool  show_fps_status = true;      // frame rate in the shell status bar

        // Shell window geometry and view state. Written back when the window
        // settles after a move/resize; restored at startup and clamped to the
        // virtual desktop if the stored rectangle is off-screen.
        float window_x = -1.f;
        float window_y = -1.f;
        float window_w = 0.f;              // 0 means "no stored geometry"
        float window_h = 0.f;
        int   shell_active_tab = 0;        // 0 executor, 1 scripts, 2 settings, 3 console
        float console_ratio = 0.2f;        // console panel height as a window fraction (0.20..0.50)
        int   font_size = 13;              // global ImGui atlas size in px (12..18)
        bool  scripts_autoexec = false;    // queue workspace scripts/autoexec.lua once after injection
    };

    struct keybind_entry_t
    {
        const char* name;
        int vk;
    };

    ui_settings_t& settings();

    void load_settings();
    void save_settings();

    // rebuilds rounding + full color palette from the accent setting
    void apply_style(ImGuiStyle& style, float dpi_scale);

    ImVec4 accent_vec(float alpha = 1.f, float mul = 1.f);
    ImU32  accent_u32(float alpha = 1.f, float mul = 1.f);

    const keybind_entry_t* keybind_list(int* count);

    std::string module_directory();
}
