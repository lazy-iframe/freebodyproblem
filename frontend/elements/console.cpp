/**************************************************************************
 * Copyright (C) 2026  Azhar Tanweer
 * Contact: azhar.tanweer404@gmail.com
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 **************************************************************************/


// The console: PX4's system shell (pxh, or nsh on a flight controller), carried over
// MAVLink in SERIAL_CONTROL.
//
// The line is edited here and sent whole when Enter is pressed. The shell PX4
// runs behind MAVLink takes backspace and the arrow keys as characters of the
// command, so sending keys as they are typed would garble every correction. It
// does echo what it receives, so nothing is echoed here.

#include "frontend/elements/console.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "backend/vehicle/firmware_profile.hpp"
#include "frontend/components/others/ui_kit.hpp"
#include "frontend/source/settings.hpp"
#include "frontend/source/terminal.hpp"
#include "frontend/source/vehicle_ui_state.hpp"
#include "imgui.h"
#include "imgui_internal.h"   // window order

namespace {

// PX4 lays its tables out for a terminal at least this wide. A narrower panel
// scrolls sideways rather than wrapping every row.
constexpr int    MIN_COLS       = 80;
constexpr size_t HISTORY_MAX    = 100;
constexpr double NO_ANSWER_S    = 3.0;
constexpr float  TEXT_SZ        = UI_SZ_BODY;
constexpr const char* INTERRUPT = "\x03";   // Ctrl-C

constexpr float BTN_W    = 40.0f;
constexpr float BTN_EDGE = 11.0f;    // in from the screen's edges: a side panel's gap and padding
constexpr float SLIDE_S  = 0.14f;    // the panel's way up or down
constexpr float GRIP_H   = 7.0f;     // the top edge, dragged to resize

bool  s_open  = false;
float s_shown = 0.0f;                // 0 shut, 1 fully up
bool  s_focused = false;             // the panel had the keyboard last frame

struct ConsoleState {
    enum class Shell { Closed, Opening, Open };

    Terminal term;
    Shell    shell        = Shell::Closed;
    double   opened_at    = 0.0;    // when it was asked for
    uint32_t reboots_seen = 0;      // the vehicle's count at that moment

    char                     input[256] = {};
    std::vector<std::string> history;
    int                      history_pos = -1;   // -1: the line being typed
    std::string              draft;              // that line, while history shows
    bool                     focus_input = false;
    bool                     to_bottom   = false;
};

VehicleUiState<ConsoleState> s_state;

int on_history(ImGuiInputTextCallbackData* d)
{
    auto& st = *static_cast<ConsoleState*>(d->UserData);
    const int n   = (int)st.history.size();
    const int was = st.history_pos;

    if (d->EventKey == ImGuiKey_UpArrow) {
        if (was == -1) { st.draft.assign(d->Buf, (size_t)d->BufTextLen); st.history_pos = n - 1; }
        else if (was > 0) --st.history_pos;
    } else if (d->EventKey == ImGuiKey_DownArrow && was != -1) {
        if (++st.history_pos >= n) st.history_pos = -1;
    }
    if (st.history_pos == was) return 0;

    const std::string& line = st.history_pos == -1 ? st.draft : st.history[(size_t)st.history_pos];
    d->DeleteChars(0, d->BufTextLen);
    d->InsertChars(0, line.c_str());
    return 0;
}

ImU32 cell_color(const Terminal::Color& c, ImU32 fallback)
{
    using Kind = Terminal::Color::Kind;
    if (c.kind == Kind::Default) return fallback;
    if (c.kind == Kind::Rgb)
        return IM_COL32((c.value >> 16) & 0xFF, (c.value >> 8) & 0xFF, c.value & 0xFF, 255);

    // The colours PX4 marks levels with take the theme's, which are chosen to
    // read on its background; the rest are light enough for a dark one.
    switch (c.value) {
    case 0: case 8:  return ui_col(col_no_link());
    case 1: case 9:  return ui_col(col_error());
    case 2: case 10: return ui_col(col_ok());
    case 3: case 11: return ui_col(col_warning());
    case 4: case 12: return IM_COL32(130, 170, 255, 255);
    case 5: case 13: return IM_COL32(215, 150, 235, 255);
    case 6: case 14: return IM_COL32(120, 215, 225, 255);
    default:         return fallback;
    }
}

void draw_line(ImDrawList* dl, ImFont* font, ImVec2 pos, float cw, float lh,
               const std::vector<Terminal::Cell>& cells)
{
    const ImU32 text_col = ui_col_text();
    const ImU32 back_col = ui_col(bg_param_list());
    for (size_t i = 0; i < cells.size(); ++i) {
        const Terminal::Cell& c = cells[i];
        const ImVec2 p{ pos.x + (float)i * cw, pos.y };
        ImU32 fg = cell_color(c.fg, text_col);
        ImU32 bg = cell_color(c.bg, back_col);
        if (c.reverse) std::swap(fg, bg);
        if (bg != back_col) dl->AddRectFilled(p, { p.x + cw, p.y + lh }, bg);
        if (c.ch > ' ') font->RenderChar(dl, TEXT_SZ, p, fg, (ImWchar)c.ch);
    }
}

void draw_terminal(ConsoleState& st, float height)
{
    // Columns only line up in a fixed-width face, whichever one the UI is set in.
    ImFont* font = ui_font_mono();
    const float cw = font->CalcTextSizeA(TEXT_SZ, FLT_MAX, 0.0f, "0").x;
    const float lh = TEXT_SZ + 3.0f;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui_popup_bg(bg_param_list()));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 6.0f, 4.0f });
    if (ImGui::BeginChild("##console_term", { -1.0f, height }, ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_AlwaysVerticalScrollbar |
                          ImGuiWindowFlags_NoNav)) {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float pad_x   = style.WindowPadding.x * 2.0f;
        const float pad_y   = style.WindowPadding.y * 2.0f;
        const float inner_w = ImGui::GetWindowWidth() - pad_x - style.ScrollbarSize;
        const int   fit     = (int)(inner_w / cw);
        const float bar_h   = fit < MIN_COLS ? style.ScrollbarSize : 0.0f;
        const float inner_h = ImGui::GetWindowHeight() - pad_y - bar_h;
        st.term.resize((int)(inner_h / lh), std::max(fit, MIN_COLS));

        // Follows new output unless scrolled back to read.
        const bool at_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f;

        const int    count  = st.term.line_count();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImDrawList*  dl     = ImGui::GetWindowDrawList();
        const float  top    = ImGui::GetScrollY() - style.WindowPadding.y;
        const int    first  = std::max(0, (int)(top / lh));
        const int    last   = std::min(count, first + st.term.rows() + 3);

        std::vector<Terminal::Cell> cells;
        for (int i = first; i < last; ++i) {
            st.term.line(i, cells);
            draw_line(dl, font, { origin.x, origin.y + (float)i * lh }, cw, lh, cells);
        }
        if (st.shell == ConsoleState::Shell::Open) {
            const ImVec2 p{ origin.x + (float)st.term.cursor_col() * cw,
                            origin.y + (float)st.term.cursor_line() * lh };
            dl->AddRectFilled(p, { p.x + cw, p.y + lh }, ui_col(accent_col(), 0.55f));
        }

        // The height left over under a whole number of rows is added at the
        // foot, so that the bottom of the scroll is exactly the terminal's screen.
        const float slack = std::max(0.0f, inner_h - (float)st.term.rows() * lh);
        ImGui::Dummy({ (float)st.term.cols() * cw, (float)count * lh + slack });
        if (at_bottom || st.to_bottom) ImGui::SetScrollHereY(1.0f);
        st.to_bottom = false;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// "/" pressed while nothing else is taking text. Read as the character, not the
// key: on many keyboard layouts it is a shifted one.
bool slash_pressed()
{
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) return false;
    for (const ImWchar c : io.InputQueueCharacters)
        if (c == '/') return true;
    return false;
}

bool has_shell(const VehicleState& vs)
{
    return vs.sysid != 0 && vs.has_heartbeat && firmware_profile(vs).system_shell().supported;
}

void start_shell(ConsoleState& st, MavlinkSender* sender, const VehicleState& vs)
{
    st.shell        = ConsoleState::Shell::Opening;
    st.opened_at    = ImGui::GetTime();
    st.reboots_seen = vs.reboot_count;
    sender->shell_write(vs.sysid, vs.compid, "\n");   // starts it, and brings its prompt
}

// Open the panel ready to type in, with the shell running.
void open_console(MavlinkSender* sender, const VehicleState& vs)
{
    s_open = true;
    if (!has_shell(vs)) return;
    ConsoleState& st = *s_state;
    if (st.shell == ConsoleState::Shell::Closed) start_shell(st, sender, vs);
    st.focus_input = true;
}

// Every frame, for a window that floats over the panels: clicking one of those
// raises it. Kept under an open popup, which has to stay on top.
void keep_in_front()
{
    ImGuiWindow*   w = ImGui::GetCurrentWindow();
    ImGuiContext&  g = *ImGui::GetCurrentContext();
    for (const ImGuiPopupData& p : g.OpenPopupStack)
        if (p.Window && p.Window->WasActive) {
            ImGui::BringWindowToDisplayBehind(w, p.Window->RootWindow);
            return;
        }
    ImGui::BringWindowToDisplayFront(w);
}

constexpr ImGuiWindowFlags FLOATING =
    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;

void draw_button(MavlinkSender* sender, const VehicleState& vs)
{
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({ screen.x - BTN_EDGE - BTN_W, screen.y - BTN_EDGE - CONSOLE_BTN_H });
    ImGui::SetNextWindowSize({ BTN_W, CONSOLE_BTN_H });
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,    { 0.0f, 0.0f });
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,    { 1.0f, 1.0f });
    if (ImGui::Begin("##console_button", nullptr,
                     FLOATING | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav)) {
        keep_in_front();
        if (ui_grid_button(">_##console", { BTN_W, CONSOLE_BTN_H })) open_console(sender, vs);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Console  ( / )");
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
}

// Title, vehicle and anything to be warned of on the left; the controls on the right.
void draw_header(ConsoleState* st, MavlinkSender* sender, const VehicleState& vs,
                 const std::string& vehicle_label)
{
    using Shell = ConsoleState::Shell;
    constexpr float H = 22.0f, GAP = 4.0f, W_SHELL = 104.0f, W = 68.0f, W_X = 28.0f;

    const ImVec2 at    = ImGui::GetCursorScreenPos();
    const float  avail = ImGui::GetContentRegionAvail().x;
    ImFont*      fm    = g_font_micro ? g_font_micro : ImGui::GetFont();
    ui_tracked_text(ImGui::GetWindowDrawList(), fm, UI_SZ_MICRO,
                    { at.x, at.y + (H - UI_SZ_MICRO) * 0.5f }, ui_col_accent(), "CONSOLE");

    const float y = ImGui::GetCursorPosY(), x0 = ImGui::GetCursorPosX();
    ImGui::SetCursorPos({ x0 + ui_tracked_width(fm, UI_SZ_MICRO, "CONSOLE") + 14.0f,
                          y + (H - ImGui::GetTextLineHeight()) * 0.5f });
    ImGui::TextDisabled("%s", vehicle_label.c_str());
    if (st && vs.armed) {
        ImGui::SameLine(0, 14);
        ImGui::TextColored(col_armed(), "ARMED: commands act at once");
    }
    if (st && st->shell == Shell::Opening && ImGui::GetTime() - st->opened_at > NO_ANSWER_S) {
        ImGui::SameLine(0, 14);
        ImGui::TextColored(col_warning(), "No answer from the vehicle's shell");
    }

    const float controls = st ? W_SHELL + (W + GAP) * 3.0f + GAP + W_X : W_X;
    ImGui::SetCursorPos({ x0 + avail - controls, y });
    if (st) {
        if (st->shell == Shell::Closed) {
            if (ui_grid_button("START SHELL###console_shell", { W_SHELL, H })) {
                start_shell(*st, sender, vs);
                st->focus_input = true;
            }
        } else if (ui_grid_button("END SHELL###console_shell", { W_SHELL, H })) {
            sender->shell_close(vs.sysid, vs.compid);
            st->shell = Shell::Closed;
            st->term.write("\x1b[0m\n[shell closed]\n");
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The shell keeps running while this panel is shut.\n"
                              "Ending it gives the vehicle back the memory it uses.");
        ImGui::SameLine(0, GAP);
        ImGui::BeginDisabled(st->shell == Shell::Closed);
        if (ui_grid_button("CTRL-C##console", { W, H })) {
            sender->shell_write(vs.sysid, vs.compid, INTERRUPT);
            st->focus_input = true;
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Stops a command that keeps running, such as top");
        ImGui::SameLine(0, GAP);
        if (ui_grid_button("COPY##console", { W, H }))
            ImGui::SetClipboardText(st->term.text().c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copies everything in the console");
        ImGui::SameLine(0, GAP);
        if (ui_grid_button("CLEAR##console", { W, H })) st->term.clear();
        ImGui::SameLine(0, GAP);
    }
    if (ui_grid_button("\xc3\x97##console_shut", { W_X, H })) s_open = false;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Close  ( Esc )");
}

void draw_command_line(ConsoleState& st, MavlinkSender* sender, const VehicleState& vs)
{
    const bool closed = st.shell == ConsoleState::Shell::Closed;
    ImGui::BeginDisabled(closed);
    if (st.focus_input && !closed) {
        ImGui::SetKeyboardFocusHere();
        st.focus_input = false;
    }
    ImGui::SetNextItemWidth(-1.0f);
    const bool entered = ImGui::InputTextWithHint(
        "##console_input", closed ? "press / to start the shell" : "press / to type a command",
        st.input, sizeof(st.input),
        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory,
        &on_history, &st);
    ImGui::EndDisabled();
    if (!entered) return;

    const std::string line = st.input;
    sender->shell_write(vs.sysid, vs.compid, line + "\n");
    if (!line.empty() && (st.history.empty() || st.history.back() != line)) {
        st.history.push_back(line);
        if (st.history.size() > HISTORY_MAX) st.history.erase(st.history.begin());
    }
    st.input[0]    = '\0';
    st.history_pos = -1;
    st.draft.clear();
    st.focus_input = true;
    st.to_bottom   = true;
}

// The panel's top edge: drag it to make the panel taller or shorter.
void draw_grip(AppSettings& settings, float screen_h)
{
    const ImVec2 wp = ImGui::GetWindowPos();
    const float  w  = ImGui::GetWindowWidth();
    ImGui::SetCursorPos({ 0.0f, 0.0f });
    ImGui::InvisibleButton("##console_grip", { w, GRIP_H });
    const bool held = ImGui::IsItemActive();
    if (held || ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    if (held && screen_h > 0.0f)
        settings.console_height = std::clamp(
            settings.console_height - ImGui::GetIO().MouseDelta.y / screen_h,
            CONSOLE_HEIGHT_MIN, CONSOLE_HEIGHT_MAX);
    if (ImGui::IsItemDeactivated()) settings_save(settings);

    const float mid = wp.x + w * 0.5f;
    ImGui::GetWindowDrawList()->AddRectFilled(
        { mid - 22.0f, wp.y + 3.0f }, { mid + 22.0f, wp.y + 5.0f },
        held || ImGui::IsItemHovered() ? ui_col_accent() : ui_col_seam(), 1.0f);
}

void draw_panel(MavlinkSender* sender, const VehicleState& vs,
                const std::string& vehicle_label, AppSettings& settings)
{
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const float  gap    = ui_panel_gap();
    const float  h      = std::max(150.0f, std::floor(screen.y * settings.console_height));
    const float  ease   = 1.0f - (1.0f - s_shown) * (1.0f - s_shown);
    ImGui::SetNextWindowPos({ gap, screen.y - (h + gap) * ease });
    ImGui::SetNextWindowSize({ screen.x - gap * 2.0f, h });

    // Dressed as a dialog, so it is glass whenever they are.
    ui_push_popup_frame();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ui_popup_bg(g_theme.bg_panel));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 12.0f, 10.0f });
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,   {  6.0f,  6.0f });
    if (ImGui::Begin("##console_panel", nullptr, FLOATING | ImGuiWindowFlags_NoScrollWithMouse)) {
        ui_glass_window(0.55f);
        keep_in_front();

        s_focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

        const ImVec2 start = ImGui::GetCursorPos();
        draw_grip(settings, screen.y);
        ImGui::SetCursorPos(start);

        const bool    shell = has_shell(vs);
        ConsoleState* st    = shell ? &*s_state : nullptr;
        draw_header(st, sender, vs, vehicle_label);
        if (st) {
            const float input_h = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
            draw_terminal(*st, std::max(40.0f, ImGui::GetContentRegionAvail().y - input_h));
            draw_command_line(*st, sender, vs);
        } else if (vs.sysid == 0 || !vs.has_heartbeat) {
            ImGui::TextDisabled("Connect to a PX4 vehicle to use its shell.");
        } else {
            ImGui::TextWrapped("%s", firmware_profile(vs).system_shell().reason);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ui_pop_popup_frame();
}

} // namespace

void console_pump(Vehicle& vehicle, const VehicleState& vs)
{
    const std::string out = vehicle.take_shell_output();
    // Most vehicles never open one: no terminal is made for them here.
    if (out.empty() && !s_state.exists()) return;

    ConsoleState& st = *s_state;
    if (!out.empty()) {
        st.term.write(out);
        if (st.shell == ConsoleState::Shell::Opening) st.shell = ConsoleState::Shell::Open;
    }
    // The shell ran on the boot that has just ended.
    if (st.shell != ConsoleState::Shell::Closed && vs.reboot_count != st.reboots_seen) {
        st.shell = ConsoleState::Shell::Closed;
        st.term.write("\x1b[0m\n[vehicle rebooted, shell closed]\n");
    }
}

void console_keys()
{
    // Not only when the panel has the keyboard: with no command line to type in,
    // nothing gives it that. A field elsewhere being typed in keeps its Escape.
    const bool typing_elsewhere = !s_focused && ImGui::GetIO().WantTextInput;
    if (!s_open || typing_elsewhere || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup) ||
        !ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        return;
    s_open = false;
    // Nothing else sees this press, the field being typed in included: what was
    // half typed is there when the panel opens again.
    ImGui::SetKeyOwner(ImGuiKey_Escape, ImHashStr("##console_escape"),
                       ImGuiInputFlags_LockThisFrame);
    ImGui::ClearActiveID();
}

float console_button_inset(float right, float bottom)
{
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const float  left   = screen.x - BTN_EDGE - BTN_W;
    if (right <= left || bottom <= screen.y - BTN_EDGE - CONSOLE_BTN_H) return 0.0f;
    return right - left;
}

void draw_console(MavlinkSender* sender, const VehicleState& vs,
                  const std::string& vehicle_label, AppSettings& settings)
{
    if (slash_pressed()) open_console(sender, vs);

    const float step = ImGui::GetIO().DeltaTime / SLIDE_S;
    s_shown = std::clamp(s_shown + (s_open ? step : -step), 0.0f, 1.0f);

    s_focused = false;   // unless the panel says otherwise
    if (s_shown <= 0.0f) draw_button(sender, vs);
    else                 draw_panel(sender, vs, vehicle_label, settings);
}
