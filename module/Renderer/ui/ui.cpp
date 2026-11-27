#include "ui.h"
#include "../graphics.h"
#include "ui_settings.h"
#include "madium_shell.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <imgui/addons/imgui_notify.h>

#include <chrono>
#include <cstdio>
#include <cmath>
#include <shellapi.h>

#include <globals.h>
#include <managers/logging/logging.h>
#include <RBX/environment/libs/http/http.hpp>

#pragma comment(lib, "shell32.lib")

std::deque<module::core::graphics::ui::ui_instruction_t> module::core::graphics::ui::ui_queue;

static std::unordered_map<std::string, bool> checkbox_states;
static std::unordered_map<std::string, float> slider_states;
static std::unordered_map<std::string, int> combo_states;
static std::unordered_map<std::string, int> listbox_states;

std::vector<module::core::graphics::ui::editor_tab_t> module::core::graphics::ui::c_ui::editor_tabs;
int module::core::graphics::ui::c_ui::active_tab = 0;
int module::core::graphics::ui::c_ui::tab_counter = 0;
int module::core::graphics::ui::c_ui::current_script = 0;

static const char* script_labels[] = {
    (("InfiniteYield")), (("UNC")), (("Vulnerability Test")), (("Unnamed-ESP")), (("Myriad")), (("Sunc")), (("Cobalt")), (("Dex"))
};

static const char* script_sources[] = {
    ("loadstring(game:HttpGet(\"https://raw.githubusercontent.com/EdgeIY/infiniteyield/master/source\"))()"),
    ("loadstring(game:HttpGet(\"https://raw.githubusercontent.com/unified-naming-convention/NamingStandard/refs/heads/main/UNCCheckEnv.lua\"))()"),
    ("loadstring(game:HttpGet(\"https://raw.githubusercontent.com/zryr/Vulnerability-Check/refs/heads/main/Script\"))()"),
    ("pcall(function() loadstring(game:HttpGet('https://raw.githubusercontent.com/ic3w0lf22/Unnamed-ESP/master/UnnamedESP.lua'))() end)"),
    ("loadstring(game:HttpGetAsync(\"https://github.com/Proton-Utilities/Myriad/releases/latest/download/myriad.luau\"))()"),
    ("getgenv().sUNCDebug = {[\"printcheckpoints\"] = false, [\"delaybetweentests\"] = 0, [\"printtesttimetaken\"] = false} loadstring(game:HttpGet(\"https://script.sunc.su/\"))()"),
    ("loadstring(game:HttpGet(\"https://github.com/notpoiu/cobalt/releases/latest/download/Cobalt.luau\"))()"),
    ("loadstring(game:HttpGet(\"https://raw.githubusercontent.com/infyiff/backup/main/dex.lua\"))()")
};

void module::core::graphics::ui::c_ui::fire_callback_void(int ref)
{
    if (ref == LUA_NOREF || ref == LUA_REFNIL) return;
    lua_State* L = globals.exploit_thread;
    if (!L) return;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    lua_pcall(L, 0, 0, 0);
}

void module::core::graphics::ui::c_ui::fire_callback_bool(int ref, bool val)
{
    if (ref == LUA_NOREF || ref == LUA_REFNIL) return;
    lua_State* L = globals.exploit_thread;
    if (!L) return;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    lua_pushboolean(L, val);
    lua_pcall(L, 1, 0, 0);
}

void module::core::graphics::ui::c_ui::fire_callback_float(int ref, float val)
{
    if (ref == LUA_NOREF || ref == LUA_REFNIL) return;
    lua_State* L = globals.exploit_thread;
    if (!L) return;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    lua_pushnumber(L, val);
    lua_pcall(L, 1, 0, 0);
}

void module::core::graphics::ui::c_ui::fire_callback_str(int ref, const std::string& val)
{
    if (ref == LUA_NOREF || ref == LUA_REFNIL) return;
    lua_State* L = globals.exploit_thread;
    if (!L) return;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    lua_pushstring(L, val.c_str());
    lua_pcall(L, 1, 0, 0);
}

void module::core::graphics::ui::c_ui::fire_callback_int(int ref, int val)
{
    if (ref == LUA_NOREF || ref == LUA_REFNIL) return;
    lua_State* L = globals.exploit_thread;
    if (!L) return;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    lua_pushinteger(L, val);
    lua_pcall(L, 1, 0, 0);
}

void module::core::graphics::ui::c_ui::fire_callback_color(int ref, float r, float g, float b, float a)
{
    if (ref == LUA_NOREF || ref == LUA_REFNIL) return;
    lua_State* L = globals.exploit_thread;
    if (!L) return;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    lua_pushnumber(L, r);
    lua_pushnumber(L, g);
    lua_pushnumber(L, b);
    lua_pushnumber(L, a);
    lua_pcall(L, 4, 0, 0);
}

void module::core::graphics::ui::c_ui::add_tab(const std::string& name, const std::string& content)
{
    tab_counter++;
    std::string tab_name = name.empty() ? (("tab ") + std::to_string(tab_counter)) : name;
    editor_tabs.emplace_back(tab_name);
    if (!content.empty())
        editor_tabs.back().editor.SetText(content);
    active_tab = static_cast<int>(editor_tabs.size()) - 1;
}

void module::core::graphics::ui::c_ui::close_tab(int index)
{
    if (index < 0 || index >= (int)editor_tabs.size()) return;
    if (editor_tabs.size() <= 1) return;
    editor_tabs.erase(editor_tabs.begin() + index);
    if (active_tab >= (int)editor_tabs.size())
        active_tab = (int)editor_tabs.size() - 1;
}

void module::core::graphics::ui::c_ui::initialize()
{
    add_tab(("tab 1"), ("print('updated')"));
    madium::initialize();
}

static void execute_script(const std::string& src)
{
    if (src.empty()) return;
    globals.execution_queue.push_back(src);
}

namespace usettings = module::core::graphics::ui::ui_settings;
using module::core::graphics::c_graphics;

static void settings_toast(const char* message)
{
    ImGuiToast toast(ImGuiToastType_Info, 2200);
    toast.set_title("%s", ("Lunar"));
    toast.set_content("%s", message);
    ImGui::InsertNotification(toast);
}

static void section_header(const char* label, float scale)
{
    using namespace ImGui;
    const ImVec2 pos = GetCursorScreenPos();
    ImDrawList* dl = GetWindowDrawList();
    const float height = GetTextLineHeight();

    dl->AddRectFilled(
        ImVec2(pos.x, pos.y + 1.f),
        ImVec2(pos.x + 3.f * scale, pos.y + height - 1.f),
        usettings::accent_u32(1.f), 1.5f * scale);

    SetCursorScreenPos(ImVec2(pos.x + 11.f * scale, pos.y));
    TextUnformatted(label);

    SetCursorScreenPos(ImVec2(pos.x, pos.y + height + 7.f * scale));
}

static void begin_card(const char* id, float scale)
{
    using namespace ImGui;
    const ImVec2 avail = GetContentRegionAvail();

    PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.072f, 0.075f, 0.084f, 0.85f));
    PushStyleColor(ImGuiCol_Border, ImVec4(1.f, 1.f, 1.f, 0.05f));
    PushStyleVar(ImGuiStyleVar_ChildRounding, 9.f * scale);
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.f * scale, 10.f * scale));

    BeginChild(id, ImVec2(avail.x, 0), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
}

static void end_card()
{
    using namespace ImGui;
    EndChild();
    PopStyleVar(2);
    PopStyleColor(2);
    Spacing();
}

static bool accent_button(const char* label, const ImVec2& size = ImVec2(0, 0))
{
    using namespace ImGui;
    PushStyleColor(ImGuiCol_Button, usettings::accent_vec(0.85f));
    PushStyleColor(ImGuiCol_ButtonHovered, usettings::accent_vec(1.f));
    PushStyleColor(ImGuiCol_ButtonActive, usettings::accent_vec(0.7f));
    const bool pressed = Button(label, size);
    PopStyleColor(3);
    return pressed;
}

static void draw_window_chrome(const char* window_name)
{
    using namespace ImGui;

    ImGuiWindow* window = FindWindowByName(window_name);
    if (!window || window->Hidden || window->Collapsed)
        return;

    const float scale = c_graphics::dpi_scale;
    ImDrawList* dl = GetBackgroundDrawList();
    const ImRect rect = window->Rect();
    const float rounding = window->WindowRounding;

    dl->AddRect(
        ImVec2(rect.Min.x - 3.f * scale, rect.Min.y - 3.f * scale),
        ImVec2(rect.Max.x + 3.f * scale, rect.Max.y + 3.f * scale),
        IM_COL32(0, 0, 0, 90), rounding + 3.f * scale, 0, 3.f * scale);
    dl->AddRect(
        ImVec2(rect.Min.x - 8.f * scale, rect.Min.y - 8.f * scale),
        ImVec2(rect.Max.x + 8.f * scale, rect.Max.y + 8.f * scale),
        IM_COL32(0, 0, 0, 50), rounding + 8.f * scale, 0, 6.f * scale);
}

static void draw_watermark(float scale)
{
    using namespace ImGui;
    const auto& s = usettings::settings();
    if (!s.watermark)
        return;

    char buffer[160];
    if (s.show_fps)
        snprintf(buffer, sizeof(buffer), ("Lunar 1.0.0  |  %d FPS"), (int)(GetIO().Framerate + 0.5f));
    else
        snprintf(buffer, sizeof(buffer), ("Lunar 1.0.0"));

    ImDrawList* dl = GetForegroundDrawList();
    const ImVec2 pad(11.f * scale, 7.f * scale);
    const ImVec2 text_size = CalcTextSize(buffer);
    const float pill_w = text_size.x + pad.x * 2.f + 10.f * scale;
    const ImVec2 pos((GetIO().DisplaySize.x - pill_w) * 0.5f, 16.f * scale);
    const ImVec2 max_pos(pos.x + pill_w, pos.y + text_size.y + pad.y * 2.f);

    dl->AddRectFilled(pos, max_pos, IM_COL32(10, 11, 15, 242), 9.f * scale);
    dl->AddRect(pos, max_pos, IM_COL32(255, 255, 255, 30), 9.f * scale, 0, 1.f * scale);

    const float center_y = (pos.y + max_pos.y) * 0.5f;
    dl->AddCircleFilled(ImVec2(pos.x + pad.x + 3.f * scale, center_y), 3.4f * scale, usettings::accent_u32(1.f));
    dl->AddText(ImVec2(pos.x + pad.x + 12.f * scale, pos.y + pad.y), IM_COL32(236, 238, 244, 255), buffer);
}

static void render_instruction(module::core::graphics::ui::ui_instruction_t* inst, const std::string& window_name)
{
    using namespace ImGui;
    switch (inst->type)
    {
    case module::core::graphics::ui::ui_instruction_t::TEXT:
    {
        if (!inst->text_title.empty() && !inst->text_content.empty())
            Text((("%s %s")), inst->text_title.c_str(), inst->text_content.c_str());
        else if (!inst->text_content.empty())
            Text((("%s")), inst->text_content.c_str());
        else
            Text((("%s")), inst->text_title.c_str());
        break;
    }
    case module::core::graphics::ui::ui_instruction_t::BUTTON:
    {
        if (Button(inst->button_title.c_str()))
            module::core::graphics::ui::c_ui::fire_callback_void(inst->button_callback);
        break;
    }
    case module::core::graphics::ui::ui_instruction_t::CHECKBOX:
    {
        std::string id = window_name + ("/") + inst->checkbox_title;
        bool& s = checkbox_states[id];
        if (Checkbox(inst->checkbox_title.c_str(), &s))
            module::core::graphics::ui::c_ui::fire_callback_bool(inst->checkbox_callback, s);
        break;
    }
    case module::core::graphics::ui::ui_instruction_t::INPUT:
    {
        if (!inst->input_title.empty())
            Text((("%s")), inst->input_title.c_str());
        char buf[512];
        strncpy_s(buf, inst->input_text.c_str(), sizeof(buf) - 1);
        std::string label = (("##input") + std::to_string(reinterpret_cast<uintptr_t>(inst)));
        if (InputText(label.c_str(), buf, sizeof(buf), ImGuiInputTextFlags_EnterReturnsTrue))
        {
            inst->input_text = buf;
            module::core::graphics::ui::c_ui::fire_callback_str(inst->input_callback, inst->input_text);
        }
        break;
    }
    case module::core::graphics::ui::ui_instruction_t::SLIDER:
    {
        std::string id = window_name + ("/") + inst->slider_title;
        float& v = slider_states[id];
        if (SliderFloat(inst->slider_title.c_str(), &v, inst->slider_min, inst->slider_max))
            module::core::graphics::ui::c_ui::fire_callback_float(inst->slider_callback, v);
        break;
    }
    case module::core::graphics::ui::ui_instruction_t::LISTBOX:
    {
        std::string id = window_name + ("/") + inst->listbox_title;
        if (!listbox_states.count(id)) listbox_states[id] = inst->current_item - 1;
        int& sel = listbox_states[id];
        if (BeginListBox(inst->listbox_title.c_str(), ImVec2(200, 100)))
        {
            for (int i = 0; i < (int)inst->items.size(); i++)
            {
                if (Selectable(inst->items[i].c_str(), sel == i))
                {
                    sel = i;
                    module::core::graphics::ui::c_ui::fire_callback_int(inst->listbox_callback, sel + 1);
                }
                if (sel == i) SetItemDefaultFocus();
            }
            EndListBox();
        }
        break;
    }
    case module::core::graphics::ui::ui_instruction_t::COMBO:
    {
        std::string id = window_name + ("/") + inst->combo_title;
        if (!combo_states.count(id)) combo_states[id] = inst->current_item - 1;
        int& sel = combo_states[id];
        std::vector<const char*> items_c;
        for (auto& item : inst->items)
            items_c.push_back(item.c_str());
        if (!items_c.empty())
        {
            if (Combo(inst->combo_title.c_str(), &sel, items_c.data(), (int)items_c.size()))
                module::core::graphics::ui::c_ui::fire_callback_int(inst->combo_callback, sel + 1);
        }
        break;
    }
    case module::core::graphics::ui::ui_instruction_t::COLOR_PICKER:
    {
        if (ColorEdit4(inst->text_title.c_str(), inst->color))
            module::core::graphics::ui::c_ui::fire_callback_color(inst->color_callback, inst->color[0], inst->color[1], inst->color[2], inst->color[3]);
        break;
    }
    case module::core::graphics::ui::ui_instruction_t::PROGRESS_BAR:
    {
        std::string overlay = std::to_string((int)(inst->progress_value * 100)) + ("%");
        ProgressBar(inst->progress_value, ImVec2(-1, 0), overlay.c_str());
        break;
    }
    case module::core::graphics::ui::ui_instruction_t::SEPARATOR: { Separator(); break; }
    case module::core::graphics::ui::ui_instruction_t::SAME_LINE: { SameLine(); break; }
    case module::core::graphics::ui::ui_instruction_t::SPACING: { Spacing(); break; }
    case module::core::graphics::ui::ui_instruction_t::TREE_NODE:
    {
        if (TreeNode(inst->treename_title.c_str()))
        {
            module::core::graphics::ui::c_ui::fire_callback_void(inst->treenode_callback);
            TreePop();
        }
        break;
    }
    case module::core::graphics::ui::ui_instruction_t::TOOLTIP:
    {
        if (IsItemHovered())
        {
            BeginTooltip();
            Text(("%s"), inst->tooltip_text.c_str());
            EndTooltip();
        }
        break;
    }
    case module::core::graphics::ui::ui_instruction_t::COLUMNS: { Columns(inst->columns_count); break; }
    case module::core::graphics::ui::ui_instruction_t::NEXT_COLUMN: { NextColumn(); break; }
    default: break;
    }
}

void module::core::graphics::ui::c_ui::draw_lua_ui()
{
    using namespace ImGui;
    std::unordered_map<std::string, std::vector<module::core::graphics::ui::ui_instruction_t*>> window_map;
    for (auto& inst : ui_queue)
        window_map[inst.ui_title].push_back(&inst);
    for (auto& [window_name, instructions] : window_map)
    {
        draw_window_chrome(window_name.c_str());
        if (!Begin(window_name.c_str())) { End(); continue; }
        bool has_tabbar = false;
        std::string tabbar_name;
        for (auto* inst : instructions)
        {
            if (inst->type == module::core::graphics::ui::ui_instruction_t::TABBAR)
            {
                has_tabbar = true;
                tabbar_name = inst->tabbar_title;
                break;
            }
        }
        if (has_tabbar && BeginTabBar(tabbar_name.c_str()))
        {
            std::unordered_map<std::string, std::vector<module::core::graphics::ui::ui_instruction_t*>> tab_content;
            for (auto* inst : instructions)
            {
                if (!inst->parent_tabbar.empty())
                    tab_content[inst->parent_tabbar].push_back(inst);
            }
            for (auto* inst : instructions)
            {
                if (inst->type == module::core::graphics::ui::ui_instruction_t::TABITEM && BeginTabItem(inst->tabitem_title.c_str()))
                {
                    auto it = tab_content.find(inst->tabitem_title);
                    if (it != tab_content.end())
                    {
                        for (auto* ci : it->second)
                            render_instruction(ci, window_name);
                    }
                    EndTabItem();
                }
            }
            EndTabBar();
        }
        for (auto* inst : instructions)
        {
            if (inst->parent_tabbar.empty() && inst->type != module::core::graphics::ui::ui_instruction_t::TABBAR)
                render_instruction(inst, window_name);
        }
        End();
    }
}

static void render_settings_tab(float scale)
{
    using namespace ImGui;
    auto& s = usettings::settings();

    section_header(("Appearance"), scale);
    begin_card(("##settings_appearance"), scale);

    bool changed = false;
    bool style_changed = false;

    if (ColorEdit4(("Accent color"), s.accent))
        changed = style_changed = true;

    if (Checkbox(("Animations"), &s.animations)) changed = true;
    if (Checkbox(("Watermark"), &s.watermark)) changed = true;
    if (Checkbox(("Show FPS counter"), &s.show_fps)) changed = true;

    if (changed) usettings::save_settings();
    if (style_changed) usettings::apply_style(GetStyle(), scale);

    end_card();

    section_header(("Behavior"), scale);
    begin_card(("##settings_behavior"), scale);

    {
        int key_count = 0;
        const usettings::keybind_entry_t* keys = usettings::keybind_list(&key_count);
        static std::vector<const char*> key_labels;
        if (key_labels.empty())
        {
            for (int i = 0; i < key_count; ++i)
                key_labels.push_back(keys[i].name);
        }

        int selected = 0;
        for (int i = 0; i < key_count; ++i)
        {
            if (keys[i].vk == s.ui_keybind)
            {
                selected = i;
                break;
            }
        }

        if (Combo(("Toggle UI keybind"), &selected, key_labels.data(), key_count))
        {
            s.ui_keybind = keys[selected].vk;
            usettings::save_settings();
            settings_toast("Toggle keybind updated");
        }
    }

    if (Checkbox(("Auto scroll output"), &s.output_auto_scroll))
        usettings::save_settings();

    if (Checkbox(("Confirm before unload"), &s.confirm_unload))
        usettings::save_settings();

    end_card();

    section_header(("Session"), scale);
    begin_card(("##settings_session"), scale);

    static char hwid_buf[200]{};
    if (!hwid_buf[0])
    {
        const std::string hwid = module::core::environment::c_http::get_hwid();
        snprintf(hwid_buf, sizeof(hwid_buf), "%s", hwid.empty() ? "<unavailable>" : hwid.c_str());
    }

    TextDisabled(("HWID"));
    PushItemWidth(-1.f);
    InputText(("##hwid"), hwid_buf, sizeof(hwid_buf), ImGuiInputTextFlags_ReadOnly);
    PopItemWidth();

    if (accent_button(("Copy HWID"), ImVec2(130.f * scale, 0)))
    {
        SetClipboardText(hwid_buf);
        settings_toast("HWID copied to clipboard");
    }
    SameLine();
    if (Button(("Open logs folder"), ImVec2(175.f * scale, 0)))
        ShellExecuteA(nullptr, ("open"), usettings::module_directory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);

    Separator();

    static float unload_timer = 0.f;
    const bool armed = unload_timer > 0.f;

    char unload_label[48];
    if (armed)
        snprintf(unload_label, sizeof(unload_label), ("Confirm unload (%d)"), (int)ceilf(unload_timer));
    else
        snprintf(unload_label, sizeof(unload_label), ("Unload"));

    PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.15f, 0.17f, 1.f));
    PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.90f, 0.22f, 0.24f, 1.f));
    PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.58f, 0.11f, 0.13f, 1.f));
    if (Button(unload_label, ImVec2(175.f * scale, 0)))
    {
        if (!s.confirm_unload || armed)
            exit(0);
        unload_timer = 4.f;
    }
    PopStyleColor(3);

    if (armed)
    {
        unload_timer -= GetIO().DeltaTime;
        if (unload_timer <= 0.f)
            unload_timer = 0.f;

        SameLine();
        TextDisabled(("press again to confirm"));
    }
    else if (s.confirm_unload)
    {
        SameLine();
        TextDisabled(("asks for confirmation first"));
    }

    end_card();
}

void module::core::graphics::ui::c_ui::draw_overlay()
{
    // The shell carries its own status bar, so the legacy watermark stays out of its way.
    if (madium::enabled())
        return;

    draw_watermark(c_graphics::dpi_scale);
}

void module::core::graphics::ui::c_ui::draw()
{
    if (madium::enabled())
    {
        madium::draw();
        return;
    }

    using namespace ImGui;
    static bool is_collapsed = false;
    const float scale = c_graphics::dpi_scale;
    auto& s = usettings::settings();

    draw_window_chrome("Lunar");

    // window fade in
    static float fade = 0.f;
    static int last_frame = -100;
    const int frame = GetFrameCount();
    const bool continuous = (frame - last_frame) <= 2;
    last_frame = frame;
    if (!s.animations)
        fade = 1.f;
    else if (!continuous)
        fade = 0.f;
    else
        fade += GetIO().DeltaTime * 6.f;
    if (fade > 1.f) fade = 1.f;

    PushStyleVar(ImGuiStyleVar_Alpha, 0.35f + 0.65f * fade);

    SetNextWindowSize(ImVec2(640 * scale, 430 * scale), ImGuiCond_FirstUseEver);
    SetNextWindowSizeConstraints(ImVec2(340 * scale, 250 * scale), ImVec2(FLT_MAX, FLT_MAX));
    if (Begin(("Lunar"), nullptr, 0))
    {
        is_collapsed = ImGui::IsWindowCollapsed();

        if (!is_collapsed)
        {
            if (BeginTabBar(("##maintabs")))
            {
                if (BeginTabItem(("Execution")))
                {
                    float button_h = 28.f * scale;
                    float tabbar_h = 26.f * scale;
                    float editor_h = GetContentRegionAvail().y - button_h - tabbar_h;
                    if (BeginTabBar(("##scripttabs"), ImGuiTabBarFlags_AutoSelectNewTabs | ImGuiTabBarFlags_Reorderable))
                    {
                        if (TabItemButton(("+"), ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip))
                            add_tab();
                        int tab_to_close = -1;
                        for (int i = 0; i < (int)editor_tabs.size(); i++)
                        {
                            auto& tab = editor_tabs[i];
                            bool is_open = true;
                            bool* p_open = editor_tabs.size() > 1 ? &is_open : nullptr;
                            if (BeginTabItem(tab.name.c_str(), p_open))
                            {
                                active_tab = i; EndTabItem();
                            }
                            if (p_open && !is_open)
                                tab_to_close = i;
                        }
                        EndTabBar();
                        if (tab_to_close != -1)
                            close_tab(tab_to_close);
                    }
                    if (active_tab >= 0 && active_tab < (int)editor_tabs.size())
                        editor_tabs[active_tab].editor.Render(("##editor"), ImVec2(0, editor_h), true);
                    if (active_tab >= 0 && active_tab < (int)editor_tabs.size())
                    {
                        if (accent_button(("Execute"), ImVec2(130.f * scale, button_h)))
                            execute_script(editor_tabs[active_tab].editor.GetText());
                        SameLine();
                        if (Button(("Clear")))
                            editor_tabs[active_tab].editor.SetText((""));
                        SameLine();
                        if (Button(("Clipboard")))
                        {
                            const char* clip = GetClipboardText();
                            if (clip) execute_script(clip);
                        }
                    }
                    EndTabItem();
                }
                if (BeginTabItem(("Scripts")))
                {
                    section_header(("Featured scripts"), scale);
                    begin_card(("##scripts_card"), scale);

                    SetNextItemWidth(-1.f);
                    Combo(("Script"), &current_script, script_labels, 8);
                    if (accent_button(("Execute"), ImVec2(130.f * scale, 0)))
                        execute_script(script_sources[current_script]);
                    SameLine();
                    if (Button(("Copy")))
                        SetClipboardText(script_sources[current_script]);
                    SameLine();
                    if (Button(("New tab")))
                        add_tab(script_labels[current_script], script_sources[current_script]);

                    end_card();
                    TextDisabled("New tab opens the script in the editor, Execute runs it right away.");
                    EndTabItem();
                }
                if (BeginTabItem(("Output")))
                {
                    static char filter_buf[64] = "";
                    if (Button(("Clear")))
                        log_mgr.clear_log_info();
                    SameLine();
                    if (Button(("Copy all")))
                    {
                        auto logs = log_mgr.get_log_info();
                        std::string out;
                        for (const auto& l : logs)
                        {
                            out += l.content;
                            out += '\n';
                        }
                        SetClipboardText(out.c_str());
                    }
                    SameLine();
                    if (Checkbox(("Auto scroll"), &s.output_auto_scroll))
                        usettings::save_settings();
                    SameLine();
                    SetNextItemWidth(180.f * scale);
                    InputTextWithHint(("##filter"), ("Filter..."), filter_buf, sizeof(filter_buf));
                    Separator();
                    ImVec2 avail = GetContentRegionAvail();
                    PushStyleColor(ImGuiCol_Border, ImVec4(1.f, 1.f, 1.f, 0.06f));
                    PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.038f, 0.040f, 0.046f, 0.95f));
                    if (BeginChild(("##output_scroll"), avail, true, ImGuiWindowFlags_HorizontalScrollbar))
                    {
                        const char* filter = filter_buf;
                        const bool has_filter = filter[0] != '\0';
                        log_mgr.for_each([&](const LogEntry& l)
                        {
                            if (!l.visible) return;
                            if (has_filter && l.content.find(filter) == std::string::npos)
                                return;
                            PushStyleColor(ImGuiCol_Text, l.color);
                            TextUnformatted(l.content.c_str());
                            PopStyleColor();
                        });
                        if (s.output_auto_scroll && GetScrollY() >= GetScrollMaxY() - 10.f)
                            SetScrollHereY(1.0f);
                    }
                    EndChild();
                    PopStyleColor(2);
                    EndTabItem();
                }
                if (BeginTabItem(("Settings")))
                {
                    render_settings_tab(scale);
                    EndTabItem();
                }
                EndTabBar();
            }

            Separator();
            TextDisabled(("Lunar 1.0.0"));
            if (s.show_fps)
            {
                SameLine();
                TextDisabled(("  |  %.0f FPS"), GetIO().Framerate);
            }
        }
    }
    End();
    PopStyleVar();

    draw_lua_ui();
}
