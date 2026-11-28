#define NOMINMAX

#include "madium_shell.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <imgui/addons/TextEditor.h>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <lstate.h>
#include <lualib.h>
#include <globals.h>
#include <Utilitys/Globals.hpp>

#include "../graphics.h"
#include "ui_settings.h"
#include <managers/logging/logging.h>

namespace module::core::graphics::ui::madium
{
    namespace usettings = module::core::graphics::ui::ui_settings;
    using module::core::graphics::c_graphics;

    bool force_enabled = false;

    namespace
    {
        constexpr const char* k_version = "v1.0.0";

        // Madium tokens, docs/UI-PLAN.md section 4.
        constexpr ImU32 k_text = IM_COL32(245, 245, 247, 255);        // text-primary
        constexpr ImU32 k_text_dim = IM_COL32(184, 184, 190, 255);    // text-secondary
        constexpr ImU32 k_text_faint = IM_COL32(110, 110, 118, 255);  // text-muted
        constexpr ImU32 k_base = IM_COL32(13, 13, 13, 255);           // bg-base
        constexpr ImU32 k_elevated = IM_COL32(20, 20, 20, 255);       // bg-elevated
        constexpr ImU32 k_active = IM_COL32(28, 28, 28, 255);         // bg-active
        constexpr ImU32 k_border = IM_COL32(28, 28, 28, 255);         // border
        constexpr ImU32 k_hair = IM_COL32(255, 255, 255, 15);         // frame ring
        constexpr ImU32 k_ok = IM_COL32(110, 231, 160, 255);          // success
        constexpr ImU32 k_warn = IM_COL32(245, 184, 93, 255);         // warning
        constexpr ImU32 k_danger = IM_COL32(242, 117, 117, 255);      // danger
        constexpr ImU32 k_close_hover = IM_COL32(229, 72, 77, 255);   // close hover

        enum class shell_tab
        {
            executor = 0,
            scripts,
            settings,
            console
        };

        enum icon_kind
        {
            icon_terminal = 0,
            icon_scripts,
            icon_settings,
            icon_console
        };

        // One .lua file found in the executor workspace. The Scripts page lists
        // these, never a hardcoded snippet list.
        struct script_file
        {
            std::string name;   // file name
            std::string label;  // path relative to the workspace root
            std::string path;   // absolute path used to read the file
            unsigned long long size = 0;
            std::string modified; // local "YYYY-MM-DD HH:MM" or "unknown"
        };

        struct shell_state_t
        {
            shell_tab tab = shell_tab::executor;
            bool console_open = true;
            bool auto_scroll = true;
            bool closing = false;
            bool editor_ready = false;
            bool maximized = false;
            ImVec2 restore_pos = ImVec2(0.f, 0.f);
            ImVec2 restore_size = ImVec2(0.f, 0.f);
            float alpha = 0.f;
            int last_frame = 0;
            char filter[96] = {};
            char status[192] = "idle";

            // Scripts page: .lua files scanned from the executor workspace.
            std::vector<script_file> scripts;
            bool scripts_dirty = true;
            std::string scripts_root;
            std::string scripts_error;

            // Run confirmation (Settings -> Confirm before Run).
            std::string pending_source;
            std::string pending_origin;
            bool confirm_requested = false;

            // Persisted window geometry. restore_geometry is consumed by the first
            // draw_frame(); geometry_dirty_frames debounces the write-back while a
            // drag/resize is still in progress.
            bool restore_geometry = false;
            int geometry_dirty_frames = 0;

            // Layout settings mirrored from ui_settings (sliders write them back).
            float console_ratio = 0.2f;
            int font_size = 13;

            // Last 50 queued script sources, walked with Up/Down in the editor.
            std::vector<std::string> history;
            int history_cursor = 0;
            std::string history_draft;

            // Scripts header Autoexec toggle and its one-shot guard.
            bool autoexec_enabled = false;
            bool autoexec_attempted = false;
            bool autoexec_queued = false;

            TextEditor editor;
        };

        shell_state_t g_state;
        bool g_initialized = false;
        bool g_watcher_started = false;
        bool g_style_dirty = false;
        bool g_reset_layout = false;
        float g_fade = 1.f;
        std::atomic<bool> g_close_requested{ false };
        std::atomic<bool> g_poll_stop{ false };

        float dpi()
        {
            const float s = c_graphics::dpi_scale;
            return (s > 0.1f && s < 4.f) ? s : 1.f;
        }

        ImU32 tint(ImU32 c, float mul)
        {
            ImU32 a = (c >> 24) & 0xFFu;
            a = (ImU32)((float)a * mul);
            if (a > 255u) a = 255u;
            return (c & 0x00FFFFFFu) | (a << 24);
        }

        ImU32 fc(ImU32 c) { return tint(c, g_fade); }

        // The shell accent is pure white by design (UI-PLAN 4.1). The legacy
        // Lunar window keeps using the user accent from ui_settings.
        ImU32 accent(float alpha, float mul = 1.f)
        {
            const ImU32 a = (ImU32)(255.f * alpha * mul);
            return fc(IM_COL32(255, 255, 255, a > 255u ? 255u : a));
        }

        void set_status(const char* text)
        {
            snprintf(g_state.status, sizeof(g_state.status), "%s", text ? text : "");
        }

        void text_at(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* text)
        {
            dl->AddText(pos, col, text);
        }

        void text_center(ImDrawList* dl, ImVec2 center, ImU32 col, const char* text)
        {
            const ImVec2 ts = ImGui::CalcTextSize(text);
            dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), col, text);
        }

        void draw_icon(ImDrawList* dl, int kind, ImVec2 c, float s, ImU32 col)
        {
            switch (kind)
            {
            case icon_terminal:
            {
                const float w = 16.f * s;
                const float h = 13.f * s;
                dl->AddRect(ImVec2(c.x - w * 0.5f, c.y - h * 0.5f),
                            ImVec2(c.x + w * 0.5f, c.y + h * 0.5f), col, 3.5f * s, 0, 1.5f * s);
                dl->AddLine(ImVec2(c.x - 4.5f * s, c.y - 3.f * s), ImVec2(c.x - 1.5f * s, c.y), col, 1.5f * s);
                dl->AddLine(ImVec2(c.x - 1.5f * s, c.y), ImVec2(c.x - 4.5f * s, c.y + 3.f * s), col, 1.5f * s);
                dl->AddLine(ImVec2(c.x + 1.f * s, c.y + 4.f * s), ImVec2(c.x + 4.5f * s, c.y + 4.f * s), col, 1.5f * s);
                break;
            }
            case icon_scripts:
            {
                const float w = 12.f * s;
                const float h = 15.f * s;
                dl->AddRect(ImVec2(c.x - w * 0.5f, c.y - h * 0.5f),
                            ImVec2(c.x + w * 0.5f, c.y + h * 0.5f), col, 2.f * s, 0, 1.4f * s);
                dl->AddLine(ImVec2(c.x - 2.5f * s, c.y - 1.f * s), ImVec2(c.x + 2.5f * s, c.y - 1.f * s), col, 1.2f * s);
                dl->AddLine(ImVec2(c.x - 2.5f * s, c.y + 2.5f * s), ImVec2(c.x + 1.f * s, c.y + 2.5f * s), col, 1.2f * s);
                break;
            }
            case icon_settings:
            {
                const float y0 = c.y - 5.f * s;
                const float y1 = c.y;
                const float y2 = c.y + 5.f * s;
                dl->AddLine(ImVec2(c.x - 7.f * s, y0), ImVec2(c.x + 7.f * s, y0), col, 1.3f * s);
                dl->AddLine(ImVec2(c.x - 7.f * s, y1), ImVec2(c.x + 7.f * s, y1), col, 1.3f * s);
                dl->AddLine(ImVec2(c.x - 7.f * s, y2), ImVec2(c.x + 7.f * s, y2), col, 1.3f * s);
                dl->AddCircleFilled(ImVec2(c.x - 2.f * s, y0), 2.4f * s, col);
                dl->AddCircleFilled(ImVec2(c.x + 3.f * s, y1), 2.4f * s, col);
                dl->AddCircleFilled(ImVec2(c.x - 4.f * s, y2), 2.4f * s, col);
                break;
            }
            default:
            {
                dl->AddRect(ImVec2(c.x - 8.f * s, c.y - 7.f * s),
                            ImVec2(c.x + 8.f * s, c.y + 7.f * s), col, 3.f * s, 0, 1.4f * s);
                for (int i = 0; i < 3; ++i)
                {
                    const float yy = c.y - 3.f * s + (float)i * 3.f * s;
                    dl->AddLine(ImVec2(c.x - 4.f * s, yy), ImVec2(c.x + 4.f * s, yy), col, 1.1f * s);
                }
                break;
            }
            }
        }

        // Primary button: fill text-primary, label in bg-base (UI-PLAN item 12).
        bool accent_button(const char* label, const ImVec2& size)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.961f, 0.961f, 0.969f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.f, 1.f, 1.f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.902f, 0.902f, 0.910f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.051f, 0.051f, 0.051f, 1.f));
            const bool pressed = ImGui::Button(label, size);
            ImGui::PopStyleColor(4);
            return pressed;
        }

        bool ghost_button(const char* label, const ImVec2& size)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1.f, 1.f, 1.f, 0.06f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.f, 1.f, 1.f, 0.10f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1.f, 1.f, 1.f, 0.14f));
            const bool pressed = ImGui::Button(label, size);
            ImGui::PopStyleColor(3);
            return pressed;
        }

        bool mini_button(const char* id, const char* label, ImVec2 pos, float width, float height, float s)
        {
            ImGui::SetCursorScreenPos(pos);
            ImGui::InvisibleButton(id, ImVec2(width, height));
            const bool hovered = ImGui::IsItemHovered();
            const bool clicked = ImGui::IsItemClicked();

            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (hovered)
                dl->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), fc(IM_COL32(255, 255, 255, 16)), 6.f * s);

            const ImVec2 ts = ImGui::CalcTextSize(label);
            dl->AddText(ImVec2(pos.x + (width - ts.x) * 0.5f, pos.y + (height - ts.y) * 0.5f),
                        fc(hovered ? k_text : k_text_dim), label);
            return clicked;
        }

        // kind 0 minimise, 1 maximise/restore, 2 close (UI-PLAN item 3).
        bool caption_button(const char* id, ImVec2 pos, float w, float h, int kind, float s)
        {
            ImGui::SetCursorScreenPos(pos);
            ImGui::InvisibleButton(id, ImVec2(w, h));
            const bool hovered = ImGui::IsItemHovered();
            const bool clicked = ImGui::IsItemClicked();

            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (hovered)
            {
                if (kind == 2)
                    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), fc(k_close_hover),
                                      8.f * s, ImDrawFlags_RoundCornersTopRight);
                else
                    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), fc(IM_COL32(255, 255, 255, 14)));
            }

            const ImVec2 c(pos.x + w * 0.5f, pos.y + h * 0.5f);
            const ImU32 col = fc(hovered ? k_text : k_text_dim);
            if (kind == 2)
            {
                dl->AddLine(ImVec2(c.x - 5.f * s, c.y - 5.f * s), ImVec2(c.x + 5.f * s, c.y + 5.f * s), col, 1.2f * s);
                dl->AddLine(ImVec2(c.x + 5.f * s, c.y - 5.f * s), ImVec2(c.x - 5.f * s, c.y + 5.f * s), col, 1.2f * s);
            }
            else if (kind == 1)
            {
                if (g_state.maximized)
                {
                    dl->AddRect(ImVec2(c.x - 5.f * s, c.y - 5.f * s), ImVec2(c.x + 3.f * s, c.y + 3.f * s),
                                col, 0.f, 0, 1.2f * s);
                    dl->AddRect(ImVec2(c.x - 2.f * s, c.y - 2.f * s), ImVec2(c.x + 6.f * s, c.y + 6.f * s),
                                col, 0.f, 0, 1.2f * s);
                }
                else
                {
                    dl->AddRect(ImVec2(c.x - 4.5f * s, c.y - 4.5f * s), ImVec2(c.x + 4.5f * s, c.y + 4.5f * s),
                                col, 0.f, 0, 1.2f * s);
                }
            }
            else
            {
                dl->AddLine(ImVec2(c.x - 4.5f * s, c.y), ImVec2(c.x + 4.5f * s, c.y), col, 1.2f * s);
            }

            if (hovered)
                ImGui::SetTooltip(kind == 2 ? "Hide overlay (INSERT)" : (kind == 1 ? "Maximise" : "Minimise"));
            return clicked;
        }

        // Rail item: 50 px, icon 18 px, active 2x24 px bar (UI-PLAN items 3 and 4).
        bool sidebar_item(const char* id, const char* label, int icon, bool active, float width, float s)
        {
            ImGui::PushID(id);
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            const ImVec2 size(width, 50.f * s);
            ImGui::InvisibleButton("##hit", size);
            const bool hovered = ImGui::IsItemHovered();
            const bool clicked = ImGui::IsItemClicked();

            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (active)
            {
                dl->AddRectFilled(ImVec2(pos.x, pos.y + 13.f * s), ImVec2(pos.x + 2.f * s, pos.y + 37.f * s),
                                  fc(k_text), 1.f * s, ImDrawFlags_RoundCornersRight);
            }
            else if (hovered)
            {
                dl->AddRectFilled(ImVec2(pos.x, pos.y + 17.f * s), ImVec2(pos.x + 2.f * s, pos.y + 33.f * s),
                                  tint(k_text, 0.4f), 1.f * s, ImDrawFlags_RoundCornersRight);
            }

            const ImU32 col = active ? fc(k_text) : (hovered ? tint(k_text, 0.9f) : tint(k_text, 0.55f));
            draw_icon(dl, icon, ImVec2(pos.x + size.x * 0.5f, pos.y + 16.f * s), s, col);
            text_center(dl, ImVec2(pos.x + size.x * 0.5f, pos.y + 35.f * s), col, label);

            ImGui::PopID();
            return clicked;
        }

        size_t queue_size()
        {
            std::lock_guard<std::mutex> lock(Shared::ExecutionRequestsMutex);
            return globals.execution_queue.size();
        }

        bool is_attached()
        {
            return globals.exploit_thread != nullptr;
        }

        int count_logs()
        {
            int n = 0;
            log_mgr.for_each([&](const LogEntry& e)
            {
                if (e.visible)
                    ++n;
            });
            return n;
        }

        void draw_log_lines(const char* filter)
        {
            const bool has_filter = filter && filter[0] != '\0';
            log_mgr.for_each([&](const LogEntry& e)
            {
                if (!e.visible)
                    return;
                if (has_filter && e.content.find(filter) == std::string::npos)
                    return;
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(e.color));
                ImGui::TextUnformatted(e.content.c_str());
                ImGui::PopStyleColor();
            });
        }

        int count_filtered_logs(const char* filter)
        {
            const bool has_filter = filter && filter[0] != '\0';
            int n = 0;
            log_mgr.for_each([&](const LogEntry& e)
            {
                if (!e.visible)
                    return;
                if (has_filter && e.content.find(filter) == std::string::npos)
                    return;
                ++n;
            });
            return n;
        }

        std::string lower_copy(std::string value)
        {
            for (char& c : value)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return value;
        }

        bool is_lua_file(const std::filesystem::path& path)
        {
            return lower_copy(path.extension().string()) == ".lua";
        }

        bool read_text_file(const std::string& path, std::string& out, std::string& error)
        {
            std::ifstream file(path, std::ios::in | std::ios::binary);
            if (!file.is_open())
            {
                error = "cannot open the file";
                return false;
            }

            std::string data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            if (file.bad())
            {
                error = "read failed";
                return false;
            }
            if (data.size() > (8u * 1024u * 1024u))
            {
                error = "file is larger than 8 MiB";
                return false;
            }

            out.swap(data);
            return true;
        }

        std::string format_file_time(const std::filesystem::file_time_type& time)
        {
            using namespace std::chrono;
            const auto system_time = time_point_cast<system_clock::duration>(
                time - std::filesystem::file_time_type::clock::now() + system_clock::now());
            const std::time_t raw = system_clock::to_time_t(system_time);

            std::tm local{};
            localtime_s(&local, &raw);

            char buf[32];
            std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d",
                          local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                          local.tm_hour, local.tm_min);
            return std::string(buf);
        }

        void add_script_file(const std::filesystem::path& workspace, const std::filesystem::path& path)
        {
            script_file entry;
            entry.name = path.filename().string();
            entry.path = path.string();

            std::error_code ec;
            const std::filesystem::path relative = std::filesystem::relative(path, workspace, ec);
            entry.label = (!ec && !relative.empty()) ? relative.generic_string() : entry.name;

            const auto size = std::filesystem::file_size(path, ec);
            entry.size = ec ? 0ull : static_cast<unsigned long long>(size);

            std::error_code time_ec;
            const auto modified = std::filesystem::last_write_time(path, time_ec);
            entry.modified = time_ec ? std::string("unknown") : format_file_time(modified);

            g_state.scripts.push_back(std::move(entry));
        }

        // Scans <workspace>\scripts recursively plus .lua files dropped straight into
        // the workspace root. Called when the Scripts page opens or Refresh is pressed,
        // never per frame.
        void refresh_workspace_scripts()
        {
            g_state.scripts.clear();
            g_state.scripts_error.clear();
            g_state.scripts_root.clear();

            const std::filesystem::path workspace = Shared::workspace_folder;
            if (workspace.empty())
            {
                g_state.scripts_error = "workspace folder is not resolved yet";
                g_state.scripts_dirty = true;   // retry next frame
                return;
            }

            g_state.scripts_dirty = false;

            std::error_code ec;
            const std::filesystem::path scripts_root = workspace / ("scripts");
            g_state.scripts_root = scripts_root.string();

            if (std::filesystem::is_directory(scripts_root, ec))
            {
                for (std::filesystem::recursive_directory_iterator it(scripts_root, ec), end;
                     !ec && it != end; it.increment(ec))
                {
                    if (!it->is_regular_file(ec))
                        continue;
                    if (is_lua_file(it->path()))
                        add_script_file(workspace, it->path());
                }
            }

            ec.clear();
            for (std::filesystem::directory_iterator it(workspace, ec), end;
                 !ec && it != end; it.increment(ec))
            {
                if (!it->is_regular_file(ec))
                    continue;
                if (is_lua_file(it->path()))
                    add_script_file(workspace, it->path());
            }

            std::sort(g_state.scripts.begin(), g_state.scripts.end(),
                [](const script_file& a, const script_file& b) { return lower_copy(a.name) < lower_copy(b.name); });
        }

        // True while the TextEditor child window owns keyboard focus, so Up/Down
        // can be intercepted before TextEditor::Render() consumes them.
        bool editor_has_focus()
        {
            ImGuiContext* ctx = ImGui::GetCurrentContext();
            if (!ctx || !ctx->NavWindow)
                return false;
            return std::strstr(ctx->NavWindow->Name, "##madium_editor") != nullptr;
        }

        void history_push(const std::string& source)
        {
            if (source.empty())
                return;

            if (!g_state.history.empty() && g_state.history.back() == source)
            {
                g_state.history_cursor = (int)g_state.history.size();
                return;
            }

            g_state.history.push_back(source);
            if (g_state.history.size() > 50)
                g_state.history.erase(g_state.history.begin());

            g_state.history_cursor = (int)g_state.history.size();
        }

        void history_move_cursor_to_end()
        {
            const int lines = g_state.editor.GetTotalLines();
            g_state.editor.SetCursorPosition(TextEditor::Coordinates(lines > 0 ? lines - 1 : 0, 0));
        }

        void history_up()
        {
            if (g_state.history.empty())
                return;

            const int size = (int)g_state.history.size();
            if (g_state.history_cursor >= size)
            {
                g_state.history_draft = g_state.editor.GetText();
                g_state.history_cursor = size - 1;
            }
            else if (g_state.history_cursor > 0)
            {
                --g_state.history_cursor;
            }
            else
            {
                return;
            }

            g_state.editor.SetText(g_state.history[g_state.history_cursor]);
            history_move_cursor_to_end();
            set_status("history: older");
        }

        void history_down()
        {
            if (g_state.history.empty())
                return;

            const int size = (int)g_state.history.size();
            if (g_state.history_cursor >= size)
                return;

            ++g_state.history_cursor;
            if (g_state.history_cursor >= size)
                g_state.editor.SetText(g_state.history_draft);
            else
                g_state.editor.SetText(g_state.history[g_state.history_cursor]);
            history_move_cursor_to_end();
            set_status("history: newer");
        }

        void run_source(const std::string& source, const char* origin)
        {
            bool blank = true;
            for (char c : source)
            {
                if (!std::isspace((unsigned char)c))
                {
                    blank = false;
                    break;
                }
            }

            if (blank)
            {
                set_status("editor is empty");
                log_mgr.add_log("[madium] nothing to run: script is empty", IM_COL32(245, 184, 93, 255));
                return;
            }

            if (usettings::settings().auto_clear_console)
                log_mgr.clear_log_info();

            {
                std::lock_guard<std::mutex> lock(Shared::ExecutionRequestsMutex);
                globals.execution_queue.push_back(source);
            }

            history_push(source);

            char buf[192];
            snprintf(buf, sizeof(buf), "queued %d bytes from %s", (int)source.size(),
                     (origin && origin[0]) ? origin : "editor");
            set_status(buf);
            log_mgr.add_log(std::string("[madium] ") + buf, IM_COL32(126, 176, 255, 255));
        }

        // One-shot after injection: when the Scripts Autoexec checkbox is on, queue
        // workspace\scripts\autoexec.lua (or workspace\autoexec.lua) through the same
        // Shared::ExecutionRequests path. It bypasses the Run confirmation modal on
        // purpose and logs that it did so.
        void try_autoexec_once()
        {
            if (g_state.autoexec_attempted)
                return;

            g_state.autoexec_attempted = true;

            if (!g_state.autoexec_enabled)
                return;

            const std::filesystem::path workspace = Shared::workspace_folder;
            if (workspace.empty())
            {
                log_mgr.add_log("[madium] autoexec: enabled but the workspace folder is unresolved",
                                IM_COL32(245, 184, 93, 255));
                return;
            }

            const std::filesystem::path candidates[] =
            {
                workspace / ("scripts") / ("autoexec.lua"),
                workspace / ("autoexec.lua"),
            };

            for (const std::filesystem::path& candidate : candidates)
            {
                std::error_code ec;
                if (!std::filesystem::is_regular_file(candidate, ec))
                    continue;

                std::string source;
                std::string error;
                if (!read_text_file(candidate.string(), source, error))
                {
                    log_mgr.add_log("[madium] autoexec: " + candidate.generic_string() + " could not be read: " + error,
                                    IM_COL32(242, 117, 117, 255));
                    continue;
                }

                log_mgr.add_log("[madium] autoexec: bypassing the Run confirmation and queuing " + candidate.generic_string(),
                                IM_COL32(126, 176, 255, 255));
                run_source(source, candidate.generic_string().c_str());
                g_state.autoexec_queued = true;
                return;
            }

            log_mgr.add_log("[madium] autoexec: enabled but no scripts/autoexec.lua or autoexec.lua was found",
                            IM_COL32(245, 184, 93, 255));
        }

        void open_script_in_editor(const script_file& file)
        {
            std::string source;
            std::string error;
            if (!read_text_file(file.path, source, error))
            {
                char buf[256];
                snprintf(buf, sizeof(buf), "could not load %s: %s", file.name.c_str(), error.c_str());
                set_status(buf);
                log_mgr.add_log(std::string("[madium] ") + buf, IM_COL32(242, 117, 117, 255));
                return;
            }

            g_state.editor.SetText(source);
            g_state.tab = shell_tab::executor;

            char buf[256];
            snprintf(buf, sizeof(buf), "loaded %s (%d bytes)", file.label.c_str(), (int)source.size());
            set_status(buf);
            log_mgr.add_log(std::string("[madium] ") + buf, IM_COL32(126, 176, 255, 255));
        }

        // Every Run action goes through here so "Confirm before Run" has exactly one
        // gate. With the setting off the source is queued immediately.
        void request_run(const std::string& source, const char* origin)
        {
            if (usettings::settings().confirm_before_run)
            {
                g_state.pending_source = source;
                g_state.pending_origin = (origin && origin[0]) ? origin : "editor";
                g_state.confirm_requested = true;
                set_status("waiting for run confirmation");
                return;
            }

            run_source(source, origin);
        }

        void draw_run_confirm(float s)
        {
            constexpr const char* popup_id = "##madium_run_confirm";

            if (g_state.confirm_requested)
            {
                ImGui::OpenPopup(popup_id);
                g_state.confirm_requested = false;
            }

            bool keep_open = true;
            if (ImGui::BeginPopupModal(popup_id, &keep_open,
                                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize))
            {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text));
                ImGui::TextUnformatted("Run this script?");
                ImGui::PopStyleColor();

                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_dim));
                ImGui::Text("%s, %d bytes", g_state.pending_origin.c_str(), (int)g_state.pending_source.size());
                ImGui::PopStyleColor();

                std::string preview;
                bool preview_cut = false;
                for (size_t i = 0; i < g_state.pending_source.size(); ++i)
                {
                    const char c = g_state.pending_source[i];
                    if (c == '\r' || c == '\n')
                    {
                        if (!preview.empty())
                            break;
                        continue;
                    }
                    if (preview.size() >= 72)
                    {
                        preview_cut = true;
                        break;
                    }
                    preview.push_back(c);
                }
                if (preview_cut)
                    preview += " ...";

                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_faint));
                ImGui::TextUnformatted(preview.c_str());
                ImGui::PopStyleColor();

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                const ImVec2 buttons(112.f * s, 30.f * s);
                if (accent_button("Run", buttons))
                {
                    run_source(g_state.pending_source, g_state.pending_origin.c_str());
                    g_state.pending_source.clear();
                    g_state.pending_origin.clear();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ghost_button("Cancel", buttons) || ImGui::IsKeyPressed(ImGuiKey_Escape))
                {
                    g_state.pending_source.clear();
                    g_state.pending_origin.clear();
                    set_status("run cancelled");
                    ImGui::CloseCurrentPopup();
                }

                ImGui::EndPopup();
            }

            if ((!keep_open || !ImGui::IsPopupOpen(popup_id)) && !g_state.pending_source.empty())
            {
                g_state.pending_source.clear();
                g_state.pending_origin.clear();
                set_status("run cancelled");
            }
        }

        void ensure_editor()
        {
            if (g_state.editor_ready)
                return;
            g_state.editor_ready = true;

            TextEditor::Palette pal = TextEditor::GetDarkPalette();
            pal[(int)TextEditor::PaletteIndex::Background] = IM_COL32(18, 18, 18, 255);
            pal[(int)TextEditor::PaletteIndex::Default] = IM_COL32(242, 242, 242, 255);
            pal[(int)TextEditor::PaletteIndex::LineNumber] = IM_COL32(124, 124, 124, 255);
            pal[(int)TextEditor::PaletteIndex::CurrentLineFill] = IM_COL32(255, 255, 255, 8);
            pal[(int)TextEditor::PaletteIndex::CurrentLineFillInactive] = IM_COL32(255, 255, 255, 4);
            pal[(int)TextEditor::PaletteIndex::CurrentLineEdge] = IM_COL32(255, 255, 255, 18);
            pal[(int)TextEditor::PaletteIndex::Selection] = IM_COL32(255, 255, 255, 56);
            pal[(int)TextEditor::PaletteIndex::Cursor] = IM_COL32(245, 245, 247, 255);
            pal[(int)TextEditor::PaletteIndex::Keyword] = IM_COL32(86, 156, 214, 255);
            pal[(int)TextEditor::PaletteIndex::Number] = IM_COL32(181, 206, 168, 255);
            pal[(int)TextEditor::PaletteIndex::String] = IM_COL32(206, 145, 120, 255);
            pal[(int)TextEditor::PaletteIndex::Comment] = IM_COL32(106, 153, 85, 255);
            pal[(int)TextEditor::PaletteIndex::Punctuation] = IM_COL32(176, 182, 196, 255);

            g_state.editor.SetPalette(pal);
            g_state.editor.SetLanguageDefinition(TextEditor::Lua());
            g_state.editor.SetTabSize(4);
            g_state.editor.SetShowWhitespaces(false);
            g_state.editor.SetText("-- Madium executor\n-- INSERT or RightCtrl toggles this window\nprint(\"hello from Madium\")");
        }

        void apply_shell_style(ImGuiStyle& st, float s, float alpha)
        {
            st.Alpha = alpha;
            st.WindowRounding = 8.f * s;
            st.ChildRounding = 8.f * s;
            st.FrameRounding = 6.f * s;
            st.PopupRounding = 8.f * s;
            st.ScrollbarRounding = 8.f * s;
            st.GrabRounding = 6.f * s;
            st.TabRounding = 6.f * s;
            st.WindowPadding = ImVec2(0.f, 0.f);
            st.FramePadding = ImVec2(10.f * s, 5.f * s);
            st.ItemSpacing = ImVec2(8.f * s, 6.f * s);
            st.ItemInnerSpacing = ImVec2(6.f * s, 4.f * s);
            st.ScrollbarSize = 10.f * s;
            st.GrabMinSize = 8.f * s;
            st.WindowBorderSize = 0.f;
            st.ChildBorderSize = 0.f;
            st.FrameBorderSize = 0.f;
            st.WindowTitleAlign = ImVec2(0.f, 0.5f);

            // Madium surfaces: bg-base #0D0D0D, elevated #141414, active #1C1C1C,
            // accent is pure white and is not used to tint surfaces.
            ImVec4* c = st.Colors;
            c[ImGuiCol_WindowBg] = ImVec4(0.051f, 0.051f, 0.051f, 0.96f);
            c[ImGuiCol_ChildBg] = ImVec4(0.f, 0.f, 0.f, 0.f);
            c[ImGuiCol_PopupBg] = ImVec4(0.078f, 0.078f, 0.078f, 0.99f);
            c[ImGuiCol_Border] = ImVec4(0.110f, 0.110f, 0.110f, 1.f);
            c[ImGuiCol_Text] = ImVec4(0.961f, 0.961f, 0.969f, 1.f);
            c[ImGuiCol_TextDisabled] = ImVec4(0.431f, 0.431f, 0.463f, 1.f);
            c[ImGuiCol_FrameBg] = ImVec4(0.078f, 0.078f, 0.078f, 1.f);
            c[ImGuiCol_FrameBgHovered] = ImVec4(0.110f, 0.110f, 0.110f, 1.f);
            c[ImGuiCol_FrameBgActive] = ImVec4(0.137f, 0.137f, 0.137f, 1.f);
            c[ImGuiCol_Button] = ImVec4(1.f, 1.f, 1.f, 0.04f);
            c[ImGuiCol_ButtonHovered] = ImVec4(1.f, 1.f, 1.f, 0.08f);
            c[ImGuiCol_ButtonActive] = ImVec4(1.f, 1.f, 1.f, 0.12f);
            c[ImGuiCol_Header] = ImVec4(0.110f, 0.110f, 0.110f, 1.f);
            c[ImGuiCol_HeaderHovered] = ImVec4(0.137f, 0.137f, 0.137f, 1.f);
            c[ImGuiCol_HeaderActive] = ImVec4(0.165f, 0.165f, 0.165f, 1.f);
            c[ImGuiCol_Separator] = ImVec4(0.110f, 0.110f, 0.110f, 1.f);
            c[ImGuiCol_SeparatorHovered] = ImVec4(0.165f, 0.165f, 0.165f, 1.f);
            c[ImGuiCol_SeparatorActive] = ImVec4(0.220f, 0.220f, 0.220f, 1.f);
            c[ImGuiCol_ScrollbarBg] = ImVec4(0.f, 0.f, 0.f, 0.f);
            c[ImGuiCol_ScrollbarGrab] = ImVec4(1.f, 1.f, 1.f, 0.10f);
            c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1.f, 1.f, 1.f, 0.20f);
            c[ImGuiCol_ScrollbarGrabActive] = ImVec4(1.f, 1.f, 1.f, 0.26f);
            c[ImGuiCol_ResizeGrip] = ImVec4(1.f, 1.f, 1.f, 0.10f);
            c[ImGuiCol_ResizeGripHovered] = ImVec4(1.f, 1.f, 1.f, 0.18f);
            c[ImGuiCol_ResizeGripActive] = ImVec4(1.f, 1.f, 1.f, 0.24f);
            c[ImGuiCol_CheckMark] = ImVec4(1.f, 1.f, 1.f, 1.f);
            c[ImGuiCol_SliderGrab] = ImVec4(1.f, 1.f, 1.f, 0.90f);
            c[ImGuiCol_SliderGrabActive] = ImVec4(1.f, 1.f, 1.f, 1.f);
            c[ImGuiCol_TextSelectedBg] = ImVec4(1.f, 1.f, 1.f, 0.22f);
            c[ImGuiCol_NavHighlight] = ImVec4(1.f, 1.f, 1.f, 0.55f);
        }

        void draw_title_bar(float s, ImVec2 wp, ImVec2 ws, float title_h)
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float lh = ImGui::GetTextLineHeight();

            dl->AddLine(ImVec2(wp.x, wp.y + title_h), ImVec2(wp.x + ws.x, wp.y + title_h), fc(k_border), 1.f);

            // 60 px logo cell with a 20 px mark.
            const float cell = 60.f * s;
            const float mark = 20.f * s;
            const ImVec2 logo(wp.x + (cell - mark) * 0.5f, wp.y + (title_h - mark) * 0.5f);
            dl->AddRectFilled(logo, ImVec2(logo.x + mark, logo.y + mark), fc(k_text), 5.f * s);
            text_center(dl, ImVec2(logo.x + mark * 0.5f, logo.y + mark * 0.5f), fc(k_base), "M");

            char center[96];
            snprintf(center, sizeof(center), "Madium   %s", k_version);
            const ImVec2 cs = ImGui::CalcTextSize(center);
            dl->AddText(ImVec2(wp.x + (ws.x - cs.x) * 0.5f, wp.y + (title_h - lh) * 0.5f),
                        fc(k_text_faint), center);

            // Three 44 px caption buttons, full titlebar height.
            const float bw = 44.f * s;
            const float bx = wp.x + ws.x - bw * 3.f;
            if (caption_button("##madium_min", ImVec2(bx, wp.y), bw, title_h, 0, s))
                g_close_requested.store(true);
            if (caption_button("##madium_max", ImVec2(bx + bw, wp.y), bw, title_h, 1, s))
            {
                if (!g_state.maximized)
                {
                    g_state.restore_pos = ImGui::GetWindowPos();
                    g_state.restore_size = ImGui::GetWindowSize();
                    g_state.maximized = true;
                }
                else
                {
                    g_state.maximized = false;
                    ImGui::SetWindowSize(g_state.restore_size);
                    ImGui::SetWindowPos(g_state.restore_pos);
                }
            }
            if (caption_button("##madium_close", ImVec2(bx + bw * 2.f, wp.y), bw, title_h, 2, s))
                g_close_requested.store(true);

            ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y));
            ImGui::InvisibleButton("##madium_drag", ImVec2(ws.x - bw * 3.f, title_h));
            if (!g_state.maximized && ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
            {
                const ImGuiIO& io = ImGui::GetIO();
                ImVec2 np(ImGui::GetWindowPos().x + io.MouseDelta.x, ImGui::GetWindowPos().y + io.MouseDelta.y);
                np.x = ImMax(np.x, -ws.x + 90.f * s);
                np.x = ImMin(np.x, io.DisplaySize.x - 90.f * s);
                np.y = ImMax(np.y, 0.f);
                np.y = ImMin(np.y, io.DisplaySize.y - 44.f * s);
                ImGui::SetWindowPos(np);
            }
        }

        void draw_sidebar(float s, ImVec2 wp, float body_y, float body_h, float rail_w)
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddLine(ImVec2(wp.x + rail_w, body_y), ImVec2(wp.x + rail_w, body_y + body_h), fc(k_border), 1.f);

            ImGui::SetCursorScreenPos(ImVec2(wp.x, body_y));
            if (ImGui::BeginChild("##madium_sidebar", ImVec2(rail_w, body_h), false,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
            {
                // 10.5 px capture label: the default atlas only ships 13 px, so the rail
                // scales its own window instead of claiming a size it cannot render.
                ImGui::SetWindowFontScale(0.82f);

                static const char* labels[] = { "Executor", "Scripts", "Settings", "Console" };
                static const int icons[] = { icon_terminal, icon_scripts, icon_settings, icon_console };

                float row_y = body_y + 8.f * s;
                for (int i = 0; i < 4; ++i)
                {
                    ImGui::SetCursorScreenPos(ImVec2(wp.x, row_y));
                    if (sidebar_item(labels[i], labels[i], icons[i], (int)g_state.tab == i, rail_w, s))
                    {
                        g_state.tab = (shell_tab)i;
                        usettings::settings().shell_active_tab = i;
                        usettings::save_settings();
                        if (g_state.tab == shell_tab::scripts)
                            g_state.scripts_dirty = true;
                    }
                    row_y += 50.f * s;
                }
            }
            ImGui::EndChild();
        }

        void draw_status_bar(float s, ImVec2 wp, ImVec2 ws)
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float status_h = 22.f * s;
            const float corner = 8.f * s;
            const float sy = wp.y + ws.y - status_h;
            const float lh = ImGui::GetTextLineHeight();
            const float ty = sy + (status_h - lh) * 0.5f;
            const float mid_y = sy + status_h * 0.5f;

            dl->AddRectFilled(ImVec2(wp.x, sy), ImVec2(wp.x + ws.x, wp.y + ws.y),
                              fc(IM_COL32(0, 0, 0, 40)), corner, ImDrawFlags_RoundCornersBottom);
            dl->AddLine(ImVec2(wp.x, sy), ImVec2(wp.x + ws.x, sy), fc(k_border), 1.f);

            const bool attached = is_attached();
            dl->AddCircleFilled(ImVec2(wp.x + 16.f * s, mid_y), 3.f * s, fc(attached ? k_ok : k_warn));
            dl->AddText(ImVec2(wp.x + 26.f * s, ty), fc(k_text_dim), attached ? "connected" : "no client");

            char buf[160];
            snprintf(buf, sizeof(buf), "queue %d   %s", (int)queue_size(), g_state.status);
            dl->AddText(ImVec2(wp.x + 112.f * s, ty), fc(k_text_faint), buf);

            char right[128];
            if (usettings::settings().show_fps_status)
                snprintf(right, sizeof(right), "INSERT or RightCtrl   %s   %.0f fps", k_version, ImGui::GetIO().Framerate);
            else
                snprintf(right, sizeof(right), "INSERT or RightCtrl   %s", k_version);
            const ImVec2 rs = ImGui::CalcTextSize(right);
            dl->AddText(ImVec2(wp.x + ws.x - 12.f * s - rs.x, ty), fc(k_text_faint), right);
        }

        void draw_executor(float s)
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 wp = ImGui::GetWindowPos();
            const ImVec2 ws = ImGui::GetWindowSize();
            const float pad = 16.f * s;
            const float x0 = wp.x + pad;
            const float y0 = wp.y + 10.f * s;
            const float inner_w = ws.x - pad * 2.f;
            const float bottom = wp.y + ws.y - 12.f * s;
            const float lh = ImGui::GetTextLineHeight();

            const float toolbar_h = 44.f * s;
            const float console_head = 36.f * s;
            const float console_ratio = ImClamp(g_state.console_ratio, 0.20f, 0.50f);
            // ws is the main content child, so add the 36 px title bar and 22 px status
            // bar back to express the ratio against the whole shell window.
            const float shell_window_h = ws.y + 58.f * s;
            float console_body = g_state.console_open ? console_ratio * shell_window_h : 0.f;
            float console_block = console_head + console_body;

            const float editor_y = y0 + toolbar_h + 8.f * s;
            const float min_editor_h = 90.f * s;
            float editor_h = bottom - console_block - 8.f * s - editor_y;
            if (editor_h < min_editor_h && g_state.console_open)
            {
                console_body = ImMax(40.f * s, console_body - (min_editor_h - editor_h));
                console_block = console_head + console_body;
                editor_h = bottom - console_block - 8.f * s - editor_y;
            }
            if (editor_h < min_editor_h)
                editor_h = min_editor_h;

            dl->AddLine(ImVec2(x0, y0 + toolbar_h), ImVec2(x0 + inner_w, y0 + toolbar_h), fc(k_border), 1.f);

            const float text_y = y0 + (toolbar_h - lh) * 0.5f;
            draw_icon(dl, icon_scripts, ImVec2(x0 + 8.f * s, y0 + toolbar_h * 0.5f), s, fc(k_text_dim));
            dl->AddText(ImVec2(x0 + 24.f * s, text_y), fc(k_text), "script.lua");

            {
                const char* badge = "LUA";
                const ImVec2 bs = ImGui::CalcTextSize(badge);
                const ImVec2 bmin(x0 + 98.f * s, y0 + (toolbar_h - 18.f * s) * 0.5f);
                const ImVec2 bmax(bmin.x + bs.x + 14.f * s, bmin.y + 18.f * s);
                dl->AddRectFilled(bmin, bmax, fc(k_elevated), 4.f * s);
                dl->AddText(ImVec2(bmin.x + 7.f * s, bmin.y + (18.f * s - bs.y) * 0.5f), fc(k_text_dim), badge);
            }

            const ImVec2 run_size(104.f * s, 28.f * s);
            const ImVec2 clear_size(64.f * s, 28.f * s);
            const float btn_y = y0 + (toolbar_h - run_size.y) * 0.5f;

            ImGui::SetCursorScreenPos(ImVec2(x0 + inner_w - run_size.x, btn_y));
            if (accent_button("Run", run_size))
                request_run(g_state.editor.GetText(), "editor");
            {
                const ImVec2 rmin = ImGui::GetItemRectMin();
                const ImVec2 rmax = ImGui::GetItemRectMax();
                const float btn_cy = (rmin.y + rmax.y) * 0.5f;
                dl->AddTriangleFilled(ImVec2(rmin.x + 14.f * s, btn_cy - 4.f * s),
                                      ImVec2(rmin.x + 14.f * s, btn_cy + 4.f * s),
                                      ImVec2(rmin.x + 21.f * s, btn_cy),
                                      fc(k_base));
            }

            ImGui::SetCursorScreenPos(ImVec2(x0 + inner_w - run_size.x - clear_size.x - 8.f * s, btn_y));
            if (ghost_button("Clear", clear_size))
            {
                g_state.editor.SetText("");
                set_status("editor cleared");
            }

            // Up/Down walk the run history instead of moving the caret. The editor's
            // own keyboard handling is suppressed for the frame that consumes the key.
            bool history_key_used = false;
            if (editor_has_focus() && ImGui::IsKeyPressed(ImGuiKey_UpArrow))
            {
                history_up();
                history_key_used = true;
            }
            else if (editor_has_focus() && ImGui::IsKeyPressed(ImGuiKey_DownArrow))
            {
                history_down();
                history_key_used = true;
            }

            if (history_key_used)
                g_state.editor.SetHandleKeyboardInputs(false);

            ImGui::SetCursorScreenPos(ImVec2(x0, editor_y));
            g_state.editor.Render("##madium_editor", ImVec2(inner_w, editor_h), false);

            if (history_key_used)
                g_state.editor.SetHandleKeyboardInputs(true);

            if (g_state.editor.IsTextChanged())
            {
                g_state.history_cursor = (int)g_state.history.size();
                g_state.history_draft = g_state.editor.GetText();
            }

            const float cy = bottom - console_block;
            dl->AddLine(ImVec2(x0, cy), ImVec2(x0 + inner_w, cy), fc(k_border), 1.f);
            dl->AddText(ImVec2(x0 + 10.f * s, cy + (console_head - lh) * 0.5f), fc(k_text_faint), "CONSOLE");

            {
                char count[24];
                snprintf(count, sizeof(count), "%d", count_logs());
                const ImVec2 cs = ImGui::CalcTextSize(count);
                const ImVec2 cmin(x0 + 82.f * s, cy + (console_head - 18.f * s) * 0.5f);
                const ImVec2 cmax(cmin.x + cs.x + 12.f * s, cmin.y + 18.f * s);
                dl->AddRectFilled(cmin, cmax, fc(k_elevated), 4.f * s);
                dl->AddText(ImVec2(cmin.x + 6.f * s, cmin.y + (18.f * s - cs.y) * 0.5f), fc(k_text_faint), count);
            }

            const float btn_cy = cy + (console_head - 22.f * s) * 0.5f;
            if (mini_button("##console_clear", "Clear", ImVec2(x0 + inner_w - 138.f * s, btn_cy), 48.f * s, 22.f * s, s))
            {
                log_mgr.clear_log_info();
                set_status("console cleared");
            }
            if (mini_button("##console_toggle", g_state.console_open ? "v" : "^",
                            ImVec2(x0 + inner_w - 82.f * s, btn_cy), 22.f * s, 22.f * s, s))
            {
                g_state.console_open = !g_state.console_open;
            }
            if (mini_button("##console_copy", "Copy",
                            ImVec2(x0 + inner_w - 56.f * s, btn_cy), 44.f * s, 22.f * s, s))
            {
                const std::vector<LogEntry> logs = log_mgr.get_log_info();
                std::string out;
                for (const auto& entry : logs)
                {
                    out += entry.content;
                    out += '\n';
                }
                ImGui::SetClipboardText(out.c_str());
                set_status("console copied");
            }

            if (g_state.console_open)
            {
                ImGui::SetCursorScreenPos(ImVec2(x0, cy + console_head));
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.22f));
                if (ImGui::BeginChild("##madium_console", ImVec2(inner_w, console_body), false, 0))
                {
                    ImGui::SetCursorPos(ImVec2(10.f * s, 8.f * s));
                    if (count_logs() == 0)
                        ImGui::TextDisabled("no output yet");
                    else
                        draw_log_lines(nullptr);
                    if (g_state.auto_scroll)
                        ImGui::SetScrollY(ImGui::GetScrollMaxY());
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
            }
        }
        void draw_scripts(float s)
        {
            const ImVec2 wp = ImGui::GetWindowPos();
            const ImVec2 ws = ImGui::GetWindowSize();
            const float pad = 16.f * s;

            ImGuiStyle& st = ImGui::GetStyle();
            const ImVec2 saved_pad = st.WindowPadding;
            st.WindowPadding = ImVec2(pad, 14.f * s);
            ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y));
            const bool open = ImGui::BeginChild("##madium_scripts", ws, false, 0);
            st.WindowPadding = saved_pad;

            if (open)
            {
                if (g_state.scripts_dirty)
                    refresh_workspace_scripts();

                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text));
                ImGui::TextUnformatted("Scripts");
                ImGui::PopStyleColor();

                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_dim));
                if (!g_state.scripts_root.empty())
                    ImGui::TextUnformatted(g_state.scripts_root.c_str());
                else
                    ImGui::TextUnformatted("Executor workspace scripts folder");
                ImGui::PopStyleColor();

                ImGui::Spacing();

                const int count = (int)g_state.scripts.size();
                char count_text[64];
                snprintf(count_text, sizeof(count_text), "%d .lua file%s", count, count == 1 ? "" : "s");
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text));
                ImGui::TextUnformatted(count_text);
                ImGui::PopStyleColor();
                ImGui::SameLine(0.f, 14.f * s);
                if (ghost_button("Refresh", ImVec2(84.f * s, 24.f * s)))
                    g_state.scripts_dirty = true;

                ImGui::SameLine(0.f, 18.f * s);
                if (ImGui::Checkbox("Autoexec", &g_state.autoexec_enabled))
                {
                    usettings::settings().scripts_autoexec = g_state.autoexec_enabled;
                    usettings::save_settings();
                }

                if (!g_state.scripts_error.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_warn));
                    ImGui::TextUnformatted(g_state.scripts_error.c_str());
                    ImGui::PopStyleColor();
                }

                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_faint));
                if (g_state.autoexec_queued)
                    ImGui::TextUnformatted("Autoexec on: queued this session. It runs once per injection; no confirmation.");
                else if (g_state.autoexec_enabled)
                    ImGui::TextUnformatted("Autoexec on: workspace\\scripts\\autoexec.lua runs once after the next injection.");
                else
                    ImGui::TextUnformatted("Autoexec off.");
                ImGui::PopStyleColor();

                ImGui::Spacing();
                ImGui::Spacing();

                if (count == 0)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_faint));
                    ImGui::TextUnformatted("No scripts found. Drop .lua files into the workspace scripts folder and press Refresh.");
                    ImGui::PopStyleColor();
                }

                for (int i = 0; i < count; ++i)
                {
                    ImGui::PushID(i);
                    const script_file& file = g_state.scripts[i];
                    const ImVec2 rp = ImGui::GetCursorScreenPos();
                    const float row_w = ImGui::GetContentRegionAvail().x;
                    const float row_h = 58.f * s;
                    const float open_w = ImMax(40.f * s, row_w - 136.f * s);

                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    dl->AddRectFilled(ImVec2(rp.x, rp.y), ImVec2(rp.x + row_w, rp.y + row_h),
                                      fc(IM_COL32(255, 255, 255, 7)), 9.f * s);
                    dl->AddRect(ImVec2(rp.x, rp.y), ImVec2(rp.x + row_w, rp.y + row_h),
                                fc(IM_COL32(255, 255, 255, 14)), 9.f * s);

                    ImGui::InvisibleButton("##open", ImVec2(open_w, row_h));
                    if (ImGui::IsItemHovered())
                        dl->AddRectFilled(ImVec2(rp.x, rp.y), ImVec2(rp.x + open_w, rp.y + row_h),
                                          fc(IM_COL32(255, 255, 255, 6)), 9.f * s);
                    if (ImGui::IsItemClicked())
                        open_script_in_editor(file);

                    dl->AddText(ImVec2(rp.x + 14.f * s, rp.y + 11.f * s), fc(k_text), file.name.c_str());
                    char meta[288];
                    snprintf(meta, sizeof(meta), "%s   %.1f KiB   modified %s", file.label.c_str(),
                             (double)file.size / 1024.0, file.modified.c_str());
                    dl->AddText(ImVec2(rp.x + 14.f * s, rp.y + 30.f * s), fc(k_text_dim), meta);

                    if (mini_button("##run", "Run", ImVec2(rp.x + row_w - 66.f * s, rp.y + 14.f * s), 50.f * s, 30.f * s, s))
                    {
                        std::string source;
                        std::string error;
                        if (read_text_file(file.path, source, error))
                        {
                            request_run(source, file.name.c_str());
                        }
                        else
                        {
                            char buf[256];
                            snprintf(buf, sizeof(buf), "could not load %s: %s", file.name.c_str(), error.c_str());
                            set_status(buf);
                            log_mgr.add_log(std::string("[madium] ") + buf, IM_COL32(242, 117, 117, 255));
                        }
                    }
                    if (mini_button("##load", "Load", ImVec2(rp.x + row_w - 124.f * s, rp.y + 14.f * s), 50.f * s, 30.f * s, s))
                        open_script_in_editor(file);

                    ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + row_h + 8.f * s));
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
        }

        void section_label(const char* text)
        {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_faint));
            ImGui::TextUnformatted(text);
            ImGui::PopStyleColor();
            ImGui::Spacing();
        }

        void draw_settings(float s)
        {
            const ImVec2 wp = ImGui::GetWindowPos();
            const ImVec2 ws = ImGui::GetWindowSize();
            const float pad = 16.f * s;

            ImGuiStyle& st = ImGui::GetStyle();
            const ImVec2 saved_pad = st.WindowPadding;
            st.WindowPadding = ImVec2(pad, 14.f * s);
            ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y));
            const bool open = ImGui::BeginChild("##madium_settings", ws, false, 0);
            st.WindowPadding = saved_pad;

            if (open)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text));
                ImGui::TextUnformatted("Settings");
                ImGui::PopStyleColor();
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_dim));
                ImGui::TextUnformatted("The shell accent is white by design. The picker only drives the legacy Lunar window.");
                ImGui::PopStyleColor();

                section_label("APPEARANCE");

                ImVec4 acc = usettings::accent_vec(-1.f);
                ImGui::SetNextItemWidth(230.f * s);
                if (ImGui::ColorEdit4("Legacy accent", &acc.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar))
                {
                    usettings::settings().accent[0] = acc.x;
                    usettings::settings().accent[1] = acc.y;
                    usettings::settings().accent[2] = acc.z;
                    usettings::settings().accent[3] = acc.w;
                    usettings::save_settings();
                    g_style_dirty = true;
                }

                if (ImGui::Checkbox("Animations", &usettings::settings().animations))
                    usettings::save_settings();
                if (ImGui::Checkbox("Show fps in legacy watermark", &usettings::settings().show_fps))
                    usettings::save_settings();

                section_label("LAYOUT");

                ImGui::SetNextItemWidth(240.f * s);
                if (ImGui::SliderFloat("Console height", &g_state.console_ratio, 0.20f, 0.50f, "%.2f of window"))
                {
                    usettings::settings().console_ratio = g_state.console_ratio;
                    usettings::save_settings();
                }
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_faint));
                ImGui::TextUnformatted("Console panel height as a fraction of the shell window (0.20 to 0.50).");
                ImGui::PopStyleColor();

                ImGui::SetNextItemWidth(240.f * s);
                if (ImGui::SliderInt("Font size", &g_state.font_size, 12, 18, "%d px"))
                {
                    usettings::settings().font_size = g_state.font_size;
                    usettings::save_settings();
                }
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_faint));
                ImGui::TextUnformatted("Global ImGui font scale (12 to 18 px). The legacy window follows it too.");
                ImGui::PopStyleColor();

                section_label("CONSOLE");

                if (ImGui::Checkbox("Auto scroll output", &g_state.auto_scroll))
                {
                    usettings::settings().output_auto_scroll = g_state.auto_scroll;
                    usettings::save_settings();
                }
                ImGui::Checkbox("Keep console panel open", &g_state.console_open);

                section_label("EXECUTION");

                if (ImGui::Checkbox("Confirm before Run", &usettings::settings().confirm_before_run))
                    usettings::save_settings();
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_faint));
                ImGui::TextUnformatted("Ask before a script is queued. Off queues immediately, no dialog.");
                ImGui::PopStyleColor();

                if (ImGui::Checkbox("Auto-clear console", &usettings::settings().auto_clear_console))
                    usettings::save_settings();
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_faint));
                ImGui::TextUnformatted("Empty the console every time a script runs.");
                ImGui::PopStyleColor();

                if (ImGui::Checkbox("Show FPS in status bar", &usettings::settings().show_fps_status))
                    usettings::save_settings();
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_faint));
                ImGui::TextUnformatted("Draw the live frame rate in the bottom status bar.");
                ImGui::PopStyleColor();

                section_label("WINDOW");

                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_dim));
                ImGui::TextUnformatted("Toggle hotkey: INSERT or RightCtrl");
                ImGui::TextUnformatted("Drag the title bar to move the window. Drag any border to resize.");
                ImGui::TextUnformatted("Feature flag: ui.txt next to Lunar-Module.dll");
                ImGui::PopStyleColor();

                if (ghost_button("Reset window position", ImVec2(190.f * s, 30.f * s)))
                    g_reset_layout = true;

                section_label("SESSION");

                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_dim));
                ImGui::Text("Engine: %s", is_attached() ? "connected" : "no client");
                ImGui::Text("Queue: %d script(s)", (int)queue_size());
                ImGui::Text("Shell: Madium %s", k_version);
                ImGui::Text("Module: %s", usettings::module_directory().c_str());
                ImGui::PopStyleColor();
            }
            ImGui::EndChild();
        }

        void draw_console(float s)
        {
            const ImVec2 wp = ImGui::GetWindowPos();
            const ImVec2 ws = ImGui::GetWindowSize();
            const float pad = 16.f * s;

            ImGuiStyle& st = ImGui::GetStyle();
            const ImVec2 saved_pad = st.WindowPadding;
            st.WindowPadding = ImVec2(pad, 14.f * s);
            ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y));
            const bool open = ImGui::BeginChild("##madium_console_tab", ws, false, 0);
            st.WindowPadding = saved_pad;

            if (open)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text));
                ImGui::TextUnformatted("Console");
                ImGui::PopStyleColor();
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_dim));
                ImGui::TextUnformatted("Engine output, executor events and shell messages.");
                ImGui::PopStyleColor();
                ImGui::Spacing();

                ImGui::SetNextItemWidth(ImMax(120.f * s, ImGui::GetContentRegionAvail().x - 320.f * s));
                ImGui::InputTextWithHint("##filter", "Filter output...", g_state.filter, sizeof(g_state.filter));
                ImGui::SameLine();
                if (ghost_button("Clear", ImVec2(66.f * s, 28.f * s)))
                {
                    log_mgr.clear_log_info();
                    set_status("console cleared");
                }
                ImGui::SameLine();
                if (ghost_button("Copy all", ImVec2(80.f * s, 28.f * s)))
                {
                    const std::vector<LogEntry> logs = log_mgr.get_log_info();
                    std::string out;
                    for (const auto& entry : logs)
                    {
                        out += entry.content;
                        out += '\n';
                    }
                    ImGui::SetClipboardText(out.c_str());
                    set_status("console copied");
                }
                ImGui::SameLine();
                {
                    char lines[64];
                    snprintf(lines, sizeof(lines), "%d / %d lines",
                             count_filtered_logs(g_state.filter), count_logs());
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_faint));
                    ImGui::TextUnformatted(lines);
                    ImGui::PopStyleColor();
                }

                ImGui::Spacing();

                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.30f));
                const ImVec2 avail = ImGui::GetContentRegionAvail();
                if (ImGui::BeginChild("##madium_log_full", ImVec2(avail.x, avail.y), false, 0))
                {
                    ImGui::SetCursorPos(ImVec2(12.f * s, 8.f * s));
                    const int total_lines = count_logs();
                    const int shown_lines = count_filtered_logs(g_state.filter);
                    if (total_lines == 0)
                        ImGui::TextDisabled("no output yet");
                    else if (shown_lines == 0)
                        ImGui::TextDisabled("no lines match the filter");
                    else
                        draw_log_lines(g_state.filter);
                    if (g_state.auto_scroll)
                        ImGui::SetScrollY(ImGui::GetScrollMaxY());
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
            }
            ImGui::EndChild();
        }

        struct desktop_rect_t
        {
            float x = 0.f;
            float y = 0.f;
            float w = 0.f;
            float h = 0.f;
        };

        desktop_rect_t virtual_desktop()
        {
            desktop_rect_t desktop;
            desktop.x = (float)GetSystemMetrics(SM_XVIRTUALSCREEN);
            desktop.y = (float)GetSystemMetrics(SM_YVIRTUALSCREEN);
            desktop.w = (float)GetSystemMetrics(SM_CXVIRTUALSCREEN);
            desktop.h = (float)GetSystemMetrics(SM_CYVIRTUALSCREEN);

            if (desktop.w <= 0.f || desktop.h <= 0.f)
            {
                const ImGuiIO& io = ImGui::GetIO();
                desktop.x = 0.f;
                desktop.y = 0.f;
                desktop.w = io.DisplaySize.x;
                desktop.h = io.DisplaySize.y;
            }

            return desktop;
        }

        // Keeps at least a slice of the title bar reachable on the virtual desktop.
        ImVec2 clamp_window_to_desktop(ImVec2 pos, ImVec2 size, const desktop_rect_t& desktop, float s)
        {
            const float visible_x = 90.f * s;
            const float visible_y = 44.f * s;

            const float min_x = desktop.x - size.x + visible_x;
            const float max_x = desktop.x + desktop.w - visible_x;
            const float min_y = desktop.y;
            const float max_y = desktop.y + desktop.h - visible_y;

            pos.x = min_x < max_x ? ImClamp(pos.x, min_x, max_x) : desktop.x;
            pos.y = min_y < max_y ? ImClamp(pos.y, min_y, max_y) : desktop.y;
            return pos;
        }

        ImVec2 clamp_size_to_desktop(ImVec2 size, const desktop_rect_t& desktop, ImVec2 min_size, ImVec2 max_size)
        {
            const float max_w = ImMax(min_size.x, ImMin(max_size.x, desktop.w));
            const float max_h = ImMax(min_size.y, ImMin(max_size.y, desktop.h));

            size.x = ImClamp(size.x, min_size.x, max_w);
            size.y = ImClamp(size.y, min_size.y, max_h);
            return size;
        }

        void draw_tab_content(float s)
        {
            switch (g_state.tab)
            {
            case shell_tab::executor: draw_executor(s); break;
            case shell_tab::scripts:  draw_scripts(s); break;
            case shell_tab::settings: draw_settings(s); break;
            case shell_tab::console:  draw_console(s); break;
            }
        }

        void draw_frame(float s)
        {
            ImGuiIO& io = ImGui::GetIO();
            ImGuiStyle& st = ImGui::GetStyle();
            const ImGuiStyle saved = st;
            apply_shell_style(st, s, g_state.alpha);

            // 1180x720 default, 800x500 minimum (UI-PLAN section 3). A geometry stored
            // in LunarUISettings.json wins on the first frame; it is clamped to the
            // virtual desktop so an unplugged monitor cannot strand the shell.
            const float def_w = ImMin(1180.f * s, io.DisplaySize.x - 24.f * s);
            const float def_h = ImMin(720.f * s, io.DisplaySize.y - 24.f * s);
            const float def_x = (io.DisplaySize.x - def_w) * 0.5f;
            const float def_y = (io.DisplaySize.y - def_h) * 0.5f;
            const float min_w = ImMin(800.f * s, def_w);
            const float min_h = ImMin(500.f * s, def_h);

            const desktop_rect_t desktop = virtual_desktop();

            ImVec2 window_pos(def_x, def_y);
            ImVec2 window_size(def_w, def_h);

            if (g_state.restore_geometry)
            {
                const usettings::ui_settings_t& saved = usettings::settings();
                window_size = clamp_size_to_desktop(ImVec2(saved.window_w, saved.window_h), desktop,
                                                    ImVec2(min_w, min_h), ImVec2(io.DisplaySize.x, io.DisplaySize.y));
                window_pos = clamp_window_to_desktop(ImVec2(saved.window_x, saved.window_y), window_size, desktop, s);
            }

            const ImGuiCond geometry_cond = (g_state.restore_geometry || g_reset_layout)
                ? ImGuiCond_Always : ImGuiCond_FirstUseEver;

            ImGui::SetNextWindowSize(window_size, geometry_cond);
            ImGui::SetNextWindowSizeConstraints(ImVec2(min_w, min_h),
                                                ImVec2(io.DisplaySize.x, io.DisplaySize.y));
            ImGui::SetNextWindowPos(window_pos, geometry_cond);
            g_state.restore_geometry = false;
            g_reset_layout = false;

            const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                           ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove;

            const bool open = ImGui::Begin("##madium_shell", nullptr, flags);
            if (open)
            {
                if (g_state.maximized)
                {
                    ImGui::SetWindowPos(ImVec2(0.f, 0.f));
                    ImGui::SetWindowSize(io.DisplaySize);
                }

                const ImVec2 wp = ImGui::GetWindowPos();
                const ImVec2 ws = ImGui::GetWindowSize();

                // Keep the in-memory geometry fresh every frame, but only write the
                // file once a move/resize has settled so a drag does not hammer the disk.
                if (!g_state.maximized)
                {
                    usettings::ui_settings_t& tracked = usettings::settings();
                    const bool changed = std::fabs(wp.x - tracked.window_x) > 0.5f ||
                                         std::fabs(wp.y - tracked.window_y) > 0.5f ||
                                         std::fabs(ws.x - tracked.window_w) > 0.5f ||
                                         std::fabs(ws.y - tracked.window_h) > 0.5f;

                    tracked.window_x = wp.x;
                    tracked.window_y = wp.y;
                    tracked.window_w = ws.x;
                    tracked.window_h = ws.y;

                    if (changed)
                        g_state.geometry_dirty_frames = 20;
                }

                if (g_state.geometry_dirty_frames > 0 && !ImGui::IsMouseDown(0))
                {
                    --g_state.geometry_dirty_frames;
                    if (g_state.geometry_dirty_frames == 0)
                    {
                        usettings::settings().shell_active_tab = (int)g_state.tab;
                        usettings::save_settings();
                    }
                }

                const float title_h = 36.f * s;
                const float status_h = 22.f * s;
                const float rail_w = 60.f * s;
                const float corner = 8.f * s;

                // shadow-high: soft rings behind the frame.
                ImDrawList* bgdl = ImGui::GetBackgroundDrawList();
                for (int i = 4; i >= 1; --i)
                {
                    const float o = (float)i * 5.f * s;
                    bgdl->AddRect(ImVec2(wp.x - o, wp.y - o + 3.f * s),
                                  ImVec2(wp.x + ws.x + o, wp.y + ws.y + o + 3.f * s),
                                  tint(IM_COL32(0, 0, 0, 18), g_fade), corner + o, 0, 2.5f * s);
                }

                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRect(ImVec2(wp.x + 0.5f * s, wp.y + 0.5f * s),
                            ImVec2(wp.x + ws.x - 0.5f * s, wp.y + ws.y - 0.5f * s),
                            fc(k_hair), corner, 0, 1.f * s);

                draw_title_bar(s, wp, ws, title_h);

                const float body_y = wp.y + title_h;
                const float body_h = ws.y - title_h - status_h;
                draw_sidebar(s, wp, body_y, body_h, rail_w);

                ImGui::SetCursorScreenPos(ImVec2(wp.x + rail_w, body_y));
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.f));
                if (ImGui::BeginChild("##madium_main", ImVec2(ws.x - rail_w, body_h), false,
                                      ImGuiWindowFlags_NoScrollbar))
                {
                    draw_tab_content(s);
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();

                draw_run_confirm(s);

                draw_status_bar(s, wp, ws);
            }
            ImGui::End();

            st = saved;
            if (g_style_dirty)
            {
                g_style_dirty = false;
                usettings::apply_style(st, s);
            }
        }

        bool read_flag_file()
        {
            const std::string dir = usettings::module_directory();
            if (dir.empty())
                return false;

            const std::string path = dir + "\\ui.txt";
            FILE* file = nullptr;
            if (fopen_s(&file, path.c_str(), "rb") != 0 || !file)
                return false;

            char buf[32] = {};
            const size_t got = fread(buf, 1, sizeof(buf) - 1, file);
            fclose(file);

            if (got == 0)
                return true;

            const char c = buf[0];
            if (c == '0' || c == 'n' || c == 'N' || c == 'f' || c == 'F')
                return false;
            return true;
        }

        void hotkey_thread_main()
        {
            bool right_ctrl_down = false;
            while (!g_poll_stop.load(std::memory_order_relaxed))
            {
                const bool down = (GetAsyncKeyState(VK_RCONTROL) & 0x8000) != 0;
                if (down && !right_ctrl_down && c_graphics::show_ui)
                {
                    g_close_requested.store(true);
                }
                else if (down && !right_ctrl_down && !c_graphics::show_ui)
                {
                    DWORD pid = 0;
                    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
                    if (pid == GetCurrentProcessId())
                        c_graphics::show_ui = true;
                }
                right_ctrl_down = down;
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
        }

        void start_hotkey_watcher()
        {
            if (g_watcher_started || g_poll_stop.load())
                return;
            g_watcher_started = true;
            std::thread(hotkey_thread_main).detach();
        }
    }

    bool enabled()
    {
        if (force_enabled)
            return true;
        static int cached = -1;
        if (cached < 0)
            cached = read_flag_file() ? 1 : 0;
        return cached == 1;
    }

    void set_enabled(bool value)
    {
        force_enabled = value;
    }

    void initialize()
    {
        if (g_initialized)
            return;
        g_initialized = true;

        g_state.auto_scroll = usettings::settings().output_auto_scroll;

        // Restore the persisted view state. Bad values fall back to the defaults.
        const usettings::ui_settings_t& saved = usettings::settings();

        const int saved_tab = saved.shell_active_tab;
        g_state.tab = (saved_tab >= 0 && saved_tab <= 3) ? (shell_tab)saved_tab : shell_tab::executor;
        g_state.console_ratio = (saved.console_ratio >= 0.20f && saved.console_ratio <= 0.50f)
            ? saved.console_ratio : 0.20f;
        g_state.font_size = (saved.font_size >= 12 && saved.font_size <= 18) ? saved.font_size : 13;
        g_state.autoexec_enabled = saved.scripts_autoexec;
        g_state.restore_geometry = saved.window_w >= 200.f && saved.window_h >= 150.f;

        if (g_state.tab == shell_tab::scripts)
            g_state.scripts_dirty = true;

        if (enabled())
        {
            ensure_editor();
            start_hotkey_watcher();
        }
    }

    void shutdown()
    {
        g_poll_stop.store(true);

        if (g_initialized)
        {
            usettings::settings().shell_active_tab = (int)g_state.tab;
            usettings::save_settings();
        }
    }

    void draw()
    {
        if (!g_initialized)
            initialize();
        if (!enabled())
            return;

        // Covers the force_enabled-after-init path.
        ensure_editor();

        ImGuiIO& io = ImGui::GetIO();

        // Global font scale: the shell, the legacy window and any other ImGui
        // surface follow this value. 13 px is the built-in atlas size.
        io.FontGlobalScale = (float)g_state.font_size / 13.f;

        try_autoexec_once();

        const float s = dpi();
        const int frame = ImGui::GetFrameCount();

        if (g_state.last_frame == 0 || frame - g_state.last_frame > 4)
        {
            g_state.alpha = 0.f;
            g_state.closing = false;
        }
        g_state.last_frame = frame;

        if (g_close_requested.exchange(false))
            g_state.closing = true;

        const float dt = (io.DeltaTime > 0.f && io.DeltaTime < 0.25f) ? io.DeltaTime : 0.016f;
        const float rate = usettings::settings().animations ? 14.f : 260.f;
        const float target = g_state.closing ? 0.f : 1.f;
        g_state.alpha += (target - g_state.alpha) * (1.f - std::exp(-rate * dt));
        if (g_state.alpha < 0.001f)
            g_state.alpha = 0.f;
        if (g_state.alpha > 1.f)
            g_state.alpha = 1.f;

        if (g_state.closing && g_state.alpha <= 0.001f)
        {
            g_state.closing = false;
            g_state.alpha = 0.f;
            c_graphics::show_ui = false;
            return;
        }

        g_fade = g_state.alpha;
        draw_frame(s);
    }
}
