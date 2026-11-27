#define NOMINMAX

#include "madium_shell.hpp"

#include <imgui/imgui.h>
#include <imgui/addons/TextEditor.h>

#include <windows.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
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

        struct script_entry
        {
            const char* name;
            const char* description;
            const char* source;
        };

        const script_entry k_scripts[] =
        {
            { "Hello World", "Minimal print to verify execution",
              "print(\"hello from Madium\")" },
            { "Place Info", "Print place id, job id and player count",
              "local players = game:GetService(\"Players\")\nprint(game.PlaceId, game.JobId, #players:GetPlayers())" },
            { "Player List", "List every player in the server",
              "local players = game:GetService(\"Players\")\nfor _, p in ipairs(players:GetPlayers()) do\n    print(p.Name, p.UserId)\nend" },
            { "Infinite Yield", "Load the Infinite Yield admin suite",
              "loadstring(game:HttpGet(\"https://raw.githubusercontent.com/EdgeIY/infiniteyield/master/source\"))()" },
            { "Dex Explorer", "Load Dex, the instance explorer",
              "loadstring(game:HttpGet(\"https://raw.githubusercontent.com/infyiff/backup/main/dex.lua\"))()" },
            { "UNC Check", "Run the unified naming convention environment check",
              "loadstring(game:HttpGet(\"https://raw.githubusercontent.com/unified-naming-convention/NamingStandard/refs/heads/main/UNCCheckEnv.lua\"))()" },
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

            {
                std::lock_guard<std::mutex> lock(Shared::ExecutionRequestsMutex);
                globals.execution_queue.push_back(source);
            }

            char buf[192];
            snprintf(buf, sizeof(buf), "queued %d bytes from %s", (int)source.size(),
                     (origin && origin[0]) ? origin : "editor");
            set_status(buf);
            log_mgr.add_log(std::string("[madium] ") + buf, IM_COL32(126, 176, 255, 255));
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
            st.WindowRounding = 14.f * s;
            st.ChildRounding = 9.f * s;
            st.FrameRounding = 7.f * s;
            st.PopupRounding = 8.f * s;
            st.ScrollbarRounding = 7.f * s;
            st.GrabRounding = 6.f * s;
            st.TabRounding = 6.f * s;
            st.WindowPadding = ImVec2(0.f, 0.f);
            st.FramePadding = ImVec2(9.f * s, 5.f * s);
            st.ItemSpacing = ImVec2(8.f * s, 6.f * s);
            st.ItemInnerSpacing = ImVec2(6.f * s, 4.f * s);
            st.ScrollbarSize = 10.f * s;
            st.GrabMinSize = 8.f * s;
            st.WindowBorderSize = 0.f;
            st.ChildBorderSize = 0.f;
            st.FrameBorderSize = 0.f;
            st.WindowTitleAlign = ImVec2(0.f, 0.5f);

            ImVec4* c = st.Colors;
            c[ImGuiCol_WindowBg] = ImVec4(0.043f, 0.051f, 0.067f, 0.94f);
            c[ImGuiCol_ChildBg] = ImVec4(0.f, 0.f, 0.f, 0.f);
            c[ImGuiCol_PopupBg] = ImVec4(0.055f, 0.063f, 0.082f, 0.98f);
            c[ImGuiCol_Border] = ImVec4(1.f, 1.f, 1.f, 0.07f);
            c[ImGuiCol_Text] = ImVec4(0.918f, 0.929f, 0.957f, 1.f);
            c[ImGuiCol_TextDisabled] = ImVec4(0.44f, 0.47f, 0.55f, 1.f);
            c[ImGuiCol_FrameBg] = ImVec4(1.f, 1.f, 1.f, 0.055f);
            c[ImGuiCol_FrameBgHovered] = ImVec4(1.f, 1.f, 1.f, 0.085f);
            c[ImGuiCol_FrameBgActive] = ImVec4(1.f, 1.f, 1.f, 0.115f);
            c[ImGuiCol_Button] = ImVec4(1.f, 1.f, 1.f, 0.07f);
            c[ImGuiCol_ButtonHovered] = ImVec4(1.f, 1.f, 1.f, 0.11f);
            c[ImGuiCol_ButtonActive] = ImVec4(1.f, 1.f, 1.f, 0.15f);
            c[ImGuiCol_Header] = ImVec4(1.f, 1.f, 1.f, 0.06f);
            c[ImGuiCol_HeaderHovered] = ImVec4(1.f, 1.f, 1.f, 0.09f);
            c[ImGuiCol_HeaderActive] = ImVec4(1.f, 1.f, 1.f, 0.12f);
            c[ImGuiCol_Separator] = ImVec4(1.f, 1.f, 1.f, 0.07f);
            c[ImGuiCol_SeparatorHovered] = ImVec4(1.f, 1.f, 1.f, 0.14f);
            c[ImGuiCol_SeparatorActive] = ImVec4(1.f, 1.f, 1.f, 0.20f);
            c[ImGuiCol_ScrollbarBg] = ImVec4(0.f, 0.f, 0.f, 0.16f);
            c[ImGuiCol_ScrollbarGrab] = ImVec4(1.f, 1.f, 1.f, 0.14f);
            c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1.f, 1.f, 1.f, 0.20f);
            c[ImGuiCol_ScrollbarGrabActive] = ImVec4(1.f, 1.f, 1.f, 0.26f);
            c[ImGuiCol_ResizeGrip] = ImVec4(1.f, 1.f, 1.f, 0.08f);
            c[ImGuiCol_ResizeGripHovered] = ImVec4(1.f, 1.f, 1.f, 0.16f);
            c[ImGuiCol_ResizeGripActive] = ImVec4(1.f, 1.f, 1.f, 0.22f);
            c[ImGuiCol_CheckMark] = usettings::accent_vec(1.f);
            c[ImGuiCol_SliderGrab] = usettings::accent_vec(0.9f);
            c[ImGuiCol_SliderGrabActive] = usettings::accent_vec(1.f);
            c[ImGuiCol_TextSelectedBg] = usettings::accent_vec(0.35f);
            c[ImGuiCol_NavHighlight] = usettings::accent_vec(0.7f);
        }

        void draw_title_bar(float s, ImVec2 wp, ImVec2 ws)
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float title_h = 46.f * s;
            const float corner = 14.f * s;
            const float lh = ImGui::GetTextLineHeight();

            dl->AddRectFilled(ImVec2(wp.x, wp.y), ImVec2(wp.x + ws.x, wp.y + title_h),
                              fc(IM_COL32(255, 255, 255, 9)), corner, ImDrawFlags_RoundCornersTop);
            dl->AddLine(ImVec2(wp.x, wp.y + title_h), ImVec2(wp.x + ws.x, wp.y + title_h), fc(k_hair), 1.f);

            const float logo_size = 24.f * s;
            const ImVec2 logo(wp.x + 18.f * s, wp.y + (title_h - logo_size) * 0.5f);
            dl->AddRectFilled(logo, ImVec2(logo.x + logo_size, logo.y + logo_size), accent(1.f), 7.f * s);
            dl->AddLine(ImVec2(logo.x + 5.f * s, logo.y + logo_size - 6.f * s),
                        ImVec2(logo.x + logo_size - 5.f * s, logo.y + logo_size - 6.f * s),
                        fc(IM_COL32(255, 255, 255, 60)), 1.2f * s);
            text_center(dl, ImVec2(logo.x + logo_size * 0.5f, logo.y + logo_size * 0.5f),
                        fc(IM_COL32(13, 16, 24, 255)), "M");

            const char* title = "Madium";
            const ImVec2 title_size = ImGui::CalcTextSize(title);
            const float title_x = logo.x + logo_size + 12.f * s;
            dl->AddText(ImVec2(title_x, wp.y + (title_h - lh) * 0.5f), fc(k_text), title);
            dl->AddText(ImVec2(title_x + title_size.x + 10.f * s, wp.y + (title_h - lh) * 0.5f + 1.f * s),
                        fc(k_text_faint), k_version);

            const float btn = 24.f * s;
            const ImVec2 close_pos(wp.x + ws.x - 16.f * s - btn, wp.y + (title_h - btn) * 0.5f);
            const ImVec2 hide_pos(close_pos.x - btn - 6.f * s, close_pos.y);
            if (title_button("##madium_hide", hide_pos, btn, false, s))
                g_close_requested.store(true);
            if (title_button("##madium_close", close_pos, btn, true, s))
                g_close_requested.store(true);

            ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y));
            ImGui::InvisibleButton("##madium_drag", ImVec2(ws.x - 96.f * s, title_h));
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
            {
                const ImGuiIO& io = ImGui::GetIO();
                ImVec2 np(ImGui::GetWindowPos().x + io.MouseDelta.x, ImGui::GetWindowPos().y + io.MouseDelta.y);
                np.x = ImMax(np.x, -ws.x + 90.f * s);
                np.x = ImMin(np.x, io.DisplaySize.x - 90.f * s);
                np.y = ImMax(np.y, 0.f);
                np.y = ImMin(np.y, io.DisplaySize.y - 48.f * s);
                ImGui::SetWindowPos(np);
            }
        }

        void draw_sidebar(float s, ImVec2 wp, ImVec2 ws, float body_y, float body_h, float sidebar_w)
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(ImVec2(wp.x, body_y), ImVec2(wp.x + sidebar_w, body_y + body_h),
                              fc(IM_COL32(0, 0, 0, 44)), 14.f * s, ImDrawFlags_RoundCornersBottomLeft);
            dl->AddLine(ImVec2(wp.x + sidebar_w, body_y), ImVec2(wp.x + sidebar_w, body_y + body_h),
                        fc(IM_COL32(255, 255, 255, 12)), 1.f);

            ImGui::SetCursorScreenPos(ImVec2(wp.x, body_y));
            if (ImGui::BeginChild("##madium_sidebar", ImVec2(sidebar_w, body_h), false,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
            {
                static const char* labels[] = { "Executor", "Scripts", "Settings", "Console" };
                static const int icons[] = { icon_terminal, icon_scripts, icon_settings, icon_console };

                float row_y = body_y + 10.f * s;
                for (int i = 0; i < 4; ++i)
                {
                    ImGui::SetCursorScreenPos(ImVec2(wp.x + 6.f * s, row_y));
                    if (sidebar_item(labels[i], labels[i], icons[i],
                                     (int)g_state.tab == i, sidebar_w - 12.f * s, s))
                    {
                        g_state.tab = (shell_tab)i;
                    }
                    row_y += 58.f * s + 4.f * s;
                }
            }
            ImGui::EndChild();
        }

        void draw_status_bar(float s, ImVec2 wp, ImVec2 ws)
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float status_h = 26.f * s;
            const float corner = 14.f * s;
            const float sy = wp.y + ws.y - status_h;
            const float lh = ImGui::GetTextLineHeight();
            const float ty = sy + (status_h - lh) * 0.5f;
            const float mid_y = sy + status_h * 0.5f;

            dl->AddRectFilled(ImVec2(wp.x, sy), ImVec2(wp.x + ws.x, wp.y + ws.y),
                              fc(IM_COL32(0, 0, 0, 58)), corner, ImDrawFlags_RoundCornersBottom);
            dl->AddLine(ImVec2(wp.x, sy), ImVec2(wp.x + ws.x, sy), fc(k_hair), 1.f);

            const bool attached = is_attached();
            dl->AddCircleFilled(ImVec2(wp.x + 18.f * s, mid_y), 3.5f * s, fc(attached ? k_ok : k_warn));
            dl->AddText(ImVec2(wp.x + 28.f * s, ty), fc(k_text_dim), attached ? "attached" : "waiting for Roblox");

            char buf[160];
            snprintf(buf, sizeof(buf), "|  queue %d  |  %s", (int)queue_size(), g_state.status);
            dl->AddText(ImVec2(wp.x + 128.f * s, ty), fc(k_text_faint), buf);

            char right[128];
            snprintf(right, sizeof(right), "INSERT / RightCtrl   %s   %.0f fps", k_version, ImGui::GetIO().Framerate);
            const ImVec2 rs = ImGui::CalcTextSize(right);
            dl->AddText(ImVec2(wp.x + ws.x - 16.f * s - rs.x, ty), fc(k_text_faint), right);
        }

        void draw_executor(float s)
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 wp = ImGui::GetWindowPos();
            const ImVec2 ws = ImGui::GetWindowSize();
            const float pad = 18.f * s;
            const float x0 = wp.x + pad;
            const float y0 = wp.y + 14.f * s;
            const float inner_w = ws.x - pad * 2.f;
            const float bottom = wp.y + ws.y - 14.f * s;
            const float lh = ImGui::GetTextLineHeight();

            const float toolbar_h = 34.f * s;
            const float console_head = 30.f * s;
            const float console_body = g_state.console_open ? 124.f * s : 0.f;
            const float console_block = console_head + console_body;

            const float editor_y = y0 + toolbar_h + 12.f * s;
            float editor_h = bottom - console_block - 12.f * s - editor_y;
            if (editor_h < 90.f * s)
                editor_h = 90.f * s;

            const float text_y = y0 + (toolbar_h - lh) * 0.5f;
            draw_icon(dl, icon_scripts, ImVec2(x0 + 8.f * s, y0 + toolbar_h * 0.5f), s, accent(1.f));
            dl->AddText(ImVec2(x0 + 22.f * s, text_y), fc(k_text), "script.lua");

            {
                const char* badge = "LUA";
                const ImVec2 bs = ImGui::CalcTextSize(badge);
                const ImVec2 bmin(x0 + 96.f * s, y0 + (toolbar_h - 18.f * s) * 0.5f);
                const ImVec2 bmax(bmin.x + bs.x + 14.f * s, bmin.y + 18.f * s);
                dl->AddRectFilled(bmin, bmax, accent(0.16f), 5.f * s);
                dl->AddText(ImVec2(bmin.x + 7.f * s, bmin.y + (18.f * s - bs.y) * 0.5f), accent(0.95f), badge);
            }

            const ImVec2 exec_size(112.f * s, 32.f * s);
            const ImVec2 clear_size(70.f * s, 32.f * s);
            const float btn_y = y0 + (toolbar_h - exec_size.y) * 0.5f;

            ImGui::SetCursorScreenPos(ImVec2(x0 + inner_w - exec_size.x, btn_y));
            if (accent_button("Execute", exec_size))
                run_source(g_state.editor.GetText(), "editor");
            {
                const ImVec2 rmin = ImGui::GetItemRectMin();
                const ImVec2 rmax = ImGui::GetItemRectMax();
                const float cy = (rmin.y + rmax.y) * 0.5f;
                dl->AddTriangleFilled(ImVec2(rmin.x + 15.f * s, cy - 5.f * s),
                                      ImVec2(rmin.x + 15.f * s, cy + 5.f * s),
                                      ImVec2(rmin.x + 23.f * s, cy),
                                      fc(IM_COL32(13, 16, 24, 255)));
            }

            ImGui::SetCursorScreenPos(ImVec2(x0 + inner_w - exec_size.x - clear_size.x - 8.f * s, btn_y));
            if (ghost_button("Clear", clear_size))
            {
                g_state.editor.SetText("");
                set_status("editor cleared");
            }

            ImGui::SetCursorScreenPos(ImVec2(x0, editor_y));
            g_state.editor.Render("##madium_editor", ImVec2(inner_w, editor_h), false);

            const float cy = bottom - console_block;
            dl->AddRectFilled(ImVec2(x0, cy), ImVec2(x0 + inner_w, cy + console_head),
                              fc(IM_COL32(255, 255, 255, 7)), 9.f * s,
                              g_state.console_open ? ImDrawFlags_RoundCornersTop : ImDrawFlags_RoundCornersAll);
            dl->AddText(ImVec2(x0 + 12.f * s, cy + (console_head - lh) * 0.5f), fc(k_text), "Console");

            {
                char count[24];
                snprintf(count, sizeof(count), "%d", count_logs());
                const ImVec2 cs = ImGui::CalcTextSize(count);
                const ImVec2 cmin(x0 + 76.f * s, cy + (console_head - 16.f * s) * 0.5f);
                const ImVec2 cmax(cmin.x + cs.x + 12.f * s, cmin.y + 16.f * s);
                dl->AddRectFilled(cmin, cmax, fc(IM_COL32(255, 255, 255, 12)), 5.f * s);
                dl->AddText(ImVec2(cmin.x + 6.f * s, cmin.y + (16.f * s - cs.y) * 0.5f), fc(k_text_dim), count);
            }

            if (mini_button("##console_clear", "Clear", ImVec2(x0 + inner_w - 132.f * s, cy + 4.f * s), 46.f * s, 22.f * s, s))
            {
                log_mgr.clear_log_info();
                set_status("console cleared");
            }
            if (mini_button("##console_toggle", g_state.console_open ? "v" : "^",
                            ImVec2(x0 + inner_w - 76.f * s, cy + 4.f * s), 22.f * s, 22.f * s, s))
            {
                g_state.console_open = !g_state.console_open;
            }
            if (mini_button("##console_copy", "Copy",
                            ImVec2(x0 + inner_w - 54.f * s, cy + 4.f * s), 42.f * s, 22.f * s, s))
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
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.30f));
                if (ImGui::BeginChild("##madium_console", ImVec2(inner_w, console_body), false, 0))
                {
                    ImGui::SetCursorPos(ImVec2(12.f * s, 8.f * s));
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
            const float pad = 18.f * s;

            ImGuiStyle& st = ImGui::GetStyle();
            const ImVec2 saved_pad = st.WindowPadding;
            st.WindowPadding = ImVec2(pad, 16.f * s);
            ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y));
            const bool open = ImGui::BeginChild("##madium_scripts", ws, false, 0);
            st.WindowPadding = saved_pad;

            if (open)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text));
                ImGui::TextUnformatted("Scripts");
                ImGui::PopStyleColor();
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_dim));
                ImGui::TextUnformatted("Open loads a snippet into the editor. Run queues it immediately.");
                ImGui::PopStyleColor();
                ImGui::Spacing();
                ImGui::Spacing();

                const int count = (int)(sizeof(k_scripts) / sizeof(k_scripts[0]));
                for (int i = 0; i < count; ++i)
                {
                    ImGui::PushID(i);
                    const script_entry& e = k_scripts[i];
                    const ImVec2 rp = ImGui::GetCursorScreenPos();
                    const float row_w = ImGui::GetContentRegionAvail().x;
                    const float row_h = 58.f * s;

                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    dl->AddRectFilled(ImVec2(rp.x, rp.y), ImVec2(rp.x + row_w, rp.y + row_h),
                                      fc(IM_COL32(255, 255, 255, 7)), 9.f * s);
                    dl->AddRect(ImVec2(rp.x, rp.y), ImVec2(rp.x + row_w, rp.y + row_h),
                                fc(IM_COL32(255, 255, 255, 14)), 9.f * s);

                    ImGui::InvisibleButton("##row", ImVec2(row_w, row_h));
                    dl->AddText(ImVec2(rp.x + 14.f * s, rp.y + 11.f * s), fc(k_text), e.name);
                    dl->AddText(ImVec2(rp.x + 14.f * s, rp.y + 30.f * s), fc(k_text_dim), e.description);

                    if (mini_button("##run", "Run", ImVec2(rp.x + row_w - 66.f * s, rp.y + 14.f * s), 50.f * s, 30.f * s, s))
                        run_source(e.source, e.name);
                    if (mini_button("##open", "Open", ImVec2(rp.x + row_w - 124.f * s, rp.y + 14.f * s), 50.f * s, 30.f * s, s))
                    {
                        g_state.editor.SetText(e.source);
                        g_state.tab = shell_tab::executor;
                        set_status("snippet loaded into editor");
                    }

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
            const float pad = 18.f * s;

            ImGuiStyle& st = ImGui::GetStyle();
            const ImVec2 saved_pad = st.WindowPadding;
            st.WindowPadding = ImVec2(pad, 16.f * s);
            ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y));
            const bool open = ImGui::BeginChild("##madium_settings", ws, false, 0);
            st.WindowPadding = saved_pad;

            if (open)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text));
                ImGui::TextUnformatted("Settings");
                ImGui::PopStyleColor();
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(k_text_dim));
                ImGui::TextUnformatted("Applies to the shell. Accent is shared with the Legacy window.");
                ImGui::PopStyleColor();

                section_label("APPEARANCE");

                ImVec4 acc = usettings::accent_vec(-1.f);
                ImGui::SetNextItemWidth(230.f * s);
                if (ImGui::ColorEdit4("Accent", &acc.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar))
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

                section_label("CONSOLE");

                if (ImGui::Checkbox("Auto scroll output", &g_state.auto_scroll))
                {
                    usettings::settings().output_auto_scroll = g_state.auto_scroll;
                    usettings::save_settings();
                }
                ImGui::Checkbox("Keep console panel open", &g_state.console_open);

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
                ImGui::Text("Engine: %s", is_attached() ? "attached" : "waiting for Roblox");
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
            const float pad = 18.f * s;

            ImGuiStyle& st = ImGui::GetStyle();
            const ImVec2 saved_pad = st.WindowPadding;
            st.WindowPadding = ImVec2(pad, 16.f * s);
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

                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 230.f * s);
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

                ImGui::Spacing();

                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.30f));
                const ImVec2 avail = ImGui::GetContentRegionAvail();
                if (ImGui::BeginChild("##madium_log_full", ImVec2(avail.x, avail.y), false, 0))
                {
                    ImGui::SetCursorPos(ImVec2(12.f * s, 8.f * s));
                    if (count_logs() == 0)
                        ImGui::TextDisabled("no output yet");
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

            const float def_w = 760.f * s;
            const float def_h = 500.f * s;
            const float def_x = (io.DisplaySize.x - def_w) * 0.5f;
            const float def_y = (io.DisplaySize.y - def_h) * 0.5f;

            ImGui::SetNextWindowSize(ImVec2(def_w, def_h),
                                     g_reset_layout ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSizeConstraints(ImVec2(600.f * s, 380.f * s),
                                                ImVec2(io.DisplaySize.x, io.DisplaySize.y));
            ImGui::SetNextWindowPos(ImVec2(def_x, def_y),
                                    g_reset_layout ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
            g_reset_layout = false;

            const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                           ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove;

            const bool open = ImGui::Begin("##madium_shell", nullptr, flags);
            if (open)
            {
                const ImVec2 wp = ImGui::GetWindowPos();
                const ImVec2 ws = ImGui::GetWindowSize();
                const float title_h = 46.f * s;
                const float status_h = 26.f * s;
                const float sidebar_w = 78.f * s;
                const float corner = 14.f * s;

                ImDrawList* bgdl = ImGui::GetBackgroundDrawList();
                for (int i = 3; i >= 1; --i)
                {
                    const float o = (float)i * 4.f * s;
                    bgdl->AddRect(ImVec2(wp.x - o, wp.y - o + 2.f * s),
                                  ImVec2(wp.x + ws.x + o, wp.y + ws.y + o + 2.f * s),
                                  tint(IM_COL32(0, 0, 0, 22), g_fade), corner + o, 0, 2.f * s);
                }

                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRect(ImVec2(wp.x, wp.y), ImVec2(wp.x + ws.x, wp.y + ws.y),
                            fc(IM_COL32(255, 255, 255, 24)), corner, 0, 1.f);

                draw_title_bar(s, wp, ws);

                const float body_y = wp.y + title_h;
                const float body_h = ws.y - title_h - status_h;
                draw_sidebar(s, wp, ws, body_y, body_h, sidebar_w);

                ImGui::SetCursorScreenPos(ImVec2(wp.x + sidebar_w, body_y));
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.f));
                if (ImGui::BeginChild("##madium_main", ImVec2(ws.x - sidebar_w, body_h), false,
                                      ImGuiWindowFlags_NoScrollbar))
                {
                    draw_tab_content(s);
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();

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

        if (enabled())
        {
            ensure_editor();
            start_hotkey_watcher();
        }
    }

    void shutdown()
    {
        g_poll_stop.store(true);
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
