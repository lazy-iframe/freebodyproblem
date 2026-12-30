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


// The console, and the two shells it holds.
//
// GCS is Swain Shell: commands to this ground station, for any vehicle in the
// fleet and on either stack. See backend/swash/gcs_shell.hpp. There is one.
//
// PX4 is the vehicle's own system shell (pxh, or nsh on a flight controller),
// carried over MAVLink in SERIAL_CONTROL. Each vehicle has its own. The line is edited here and sent whole when Enter is pressed. The shell PX4
// runs behind MAVLink takes backspace and the arrow keys as characters of the
// command, so sending keys as they are typed would garble every correction. It
// does echo what it receives, so nothing is echoed here.

#include "frontend/elements/console.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "backend/link/fleet.hpp"
#include "backend/swash/gcs_shell.hpp"
#include "backend/vehicle/firmware_profile.hpp"
#include "frontend/components/others/ui_kit.hpp"
#include "frontend/elements/center_view.hpp"
#include "frontend/elements/topbar.hpp"
#include "frontend/source/cache_dir.hpp"
#include "frontend/source/settings.hpp"
#include "frontend/source/terminal.hpp"
#include "frontend/source/vehicle_ui_state.hpp"
#include "lib/text.hpp"
#include "imgui.h"
#include "imgui_internal.h"   // window order

namespace {

// PX4 lays its tables out for a terminal at least this wide. A narrower panel
// scrolls sideways rather than wrapping every row. Swash's own output is wrapped.
constexpr int    PX4_COLS       = 80;
constexpr int    SWASH_COLS     = 20;
constexpr size_t HISTORY_MAX    = 100;
constexpr double NO_ANSWER_S    = 3.0;
constexpr float  TEXT_SZ        = UI_SZ_CONSOLE;
constexpr const char* INTERRUPT = "\x03";   // Ctrl-C

// The prompt, and the field's border while it has the keyboard.
ImU32 prompt_col()
{
    return theme_is_light() ? IM_COL32(0, 96, 116, 255) : IM_COL32(60, 215, 235, 255);
}

// Two of the 256 palette colours, which cell_color() draws as prompt_col() and the
// theme's accent, so that lines already printed follow a change of theme.
constexpr uint32_t    PROMPT_INDEX  = 45;
constexpr const char* PROMPT_ESCAPE = "\x1b[38;5;45m";
constexpr uint32_t    ACCENT_INDEX  = 214;
constexpr const char* ACCENT_ESCAPE = "\x1b[38;5;214m";
constexpr const char* SWASH_PROMPT   = "swash>";
constexpr const char* CONFIRM_PROMPT = "confirm [Y/n]>";

constexpr float BTN_W    = 40.0f;
constexpr float BTN_EDGE = 11.0f;    // in from the screen's edges: a side panel's gap and padding
constexpr float SLIDE_S  = 0.14f;    // the panel's way up or down
constexpr float GRIP_H   = 7.0f;     // the top edge, dragged to resize

bool  s_open  = false;
float s_shown = 0.0f;                // 0 shut, 1 fully up
bool  s_focused = false;             // the panel had the keyboard last frame

// What either shell needs on screen: its output, and the line being typed.
struct Screen {
    Terminal                 term;
    char                     input[512] = {};
    std::vector<std::string> history;
    int                      history_pos = -1;   // -1: the line being typed
    std::string              draft;              // that line, while history shows
    bool                     focus_input = false;
    bool                     to_bottom   = false;
    int                      filled      = 0;    // rows of the screen written to: see blank_rows()

    // Keeps the line in the history and empties the field for the next.
    void entered()
    {
        const std::string line = input;
        if (!line.empty() && (history.empty() || history.back() != line)) {
            history.push_back(line);
            if (history.size() > HISTORY_MAX) history.erase(history.begin());
        }
        input[0]    = '\0';
        history_pos = -1;
        draft.clear();
        focus_input = to_bottom = true;
    }
};

struct ConsoleState : Screen {
    enum class Shell { Closed, Opening, Open };
    Shell    shell        = Shell::Closed;
    double   opened_at    = 0.0;    // when it was asked for
    uint32_t reboots_seen = 0;      // the vehicle's count at that moment
};

VehicleUiState<ConsoleState> s_state;

struct Gcs : Screen {
    GcsShell shell;

    // Set while the line's critical commands wait for the operator. The next thing
    // entered is the answer.
    std::optional<swash::Pending> question;

    void answer(bool yes)
    {
        if (!question) return;
        if (yes) question->accept();
        else     question->refuse({});
        question.reset();
        input[0]    = '\0';
        focus_input = to_bottom = true;
    }

    explicit Gcs(Fleet& fleet) : shell(fleet, hooks()) {}

private:
    GcsShell::Hooks hooks();
};
std::unique_ptr<Gcs> s_gcs;      // from the first frame on

bool s_px4_chosen = false;       // the switch; it holds only where there is a PX4 shell

int on_history(ImGuiInputTextCallbackData* d)
{
    auto& st = *static_cast<Screen*>(d->UserData);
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
    case PROMPT_INDEX: return prompt_col();
    case ACCENT_INDEX: return ui_col_accent();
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

// The rows at the foot of the screen that nothing has been written to yet. Output is drawn
// that much lower, so that it fills from the bottom up. A row once written to counts for
// good, or a program that redraws the screen, such as PX4's top, would make it jump.
int blank_rows(Screen& st, bool cursor)
{
    const int before = st.term.line_count() - st.term.rows();   // in the scrollback
    if (cursor) st.filled = std::max(st.filled, st.term.cursor_line() - before + 1);
    std::vector<Terminal::Cell> cells;
    for (int row = st.term.rows(); row > st.filled; --row) {
        st.term.line(before + row - 1, cells);
        if (std::any_of(cells.begin(), cells.end(), [](const Terminal::Cell& c) { return c.ch > ' '; }))
            st.filled = row;
    }
    return st.term.rows() - st.filled;
}

void draw_terminal(Screen& st, float height, int min_cols, bool cursor)
{
    // Columns only line up in a fixed-width face, whichever one the UI is set in.
    ImFont* font = ui_font_console();
    // Whole pixels, for a fallback face too: see where main.cpp loads the console's.
    const float cw = std::max(1.0f, std::round(font->CalcTextSizeA(TEXT_SZ, FLT_MAX, 0.0f, "0").x));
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
        const float bar_h   = fit < min_cols ? style.ScrollbarSize : 0.0f;
        const float inner_h = ImGui::GetWindowHeight() - pad_y - bar_h;
        const int   rows = st.term.rows(), cols = st.term.cols();
        st.term.resize((int)(inner_h / lh), std::max(fit, min_cols));
        if (st.term.rows() != rows || st.term.cols() != cols) st.filled = 0;   // lines have moved

        // Follows new output unless scrolled back to read.
        const bool at_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f;

        const int    count  = st.term.line_count();
        const int    blank  = blank_rows(st, cursor);
        const float  down   = (float)blank * lh;
        const ImVec2 at     = ImGui::GetCursorScreenPos();
        const ImVec2 origin{ at.x, at.y + down };
        ImDrawList*  dl     = ImGui::GetWindowDrawList();
        const float  top    = ImGui::GetScrollY() - style.WindowPadding.y - down;
        const int    first  = std::max(0, (int)(top / lh));
        const int    last   = std::min(count - blank, first + st.term.rows() + 3);

        std::vector<Terminal::Cell> cells;
        for (int i = first; i < last; ++i) {
            st.term.line(i, cells);
            draw_line(dl, font, { origin.x, origin.y + (float)i * lh }, cw, lh, cells);
        }
        if (cursor) {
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

bool px4_shown(const VehicleState& vs) { return s_px4_chosen && has_shell(vs); }

// Open the panel ready to type in, with the shell it shows running.
void open_console(MavlinkSender* sender, const VehicleState& vs)
{
    s_open = true;
    if (!px4_shown(vs)) { s_gcs->focus_input = true; return; }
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

// ── Swain Shell ───────────────────────────────────────────────────────────────

// For the terminal: with nothing in it that would move the cursor or change the
// colour. A vehicle's name or its modes could carry anything.
std::string plain(std::string_view text)
{
    std::string out(text);
    for (char& c : out)
        if ((unsigned char)c < 0x20 && c != '\n') c = ' ';
    out.erase(std::remove(out.begin(), out.end(), '\x7f'), out.end());
    return out;
}

// Broken between words to fit `cols`, which the terminal would do inside them.
std::string wrapped(const std::string& text, size_t cols)
{
    std::string out;
    size_t from = 0;
    while (from <= text.size()) {
        const size_t end  = std::min(text.find('\n', from), text.size());
        std::string  line = text.substr(from, end - from);
        while (line.size() > cols) {
            const size_t space = line.rfind(' ', cols);
            const bool   word  = space != std::string::npos && line.find_first_not_of(' ') < space;
            const size_t cut   = word ? space : cols;
            out += line.substr(0, cut) + "\n";
            line.erase(0, word ? cut + 1 : cut);
        }
        out += line;
        if (end == text.size()) break;
        out += '\n';
        from = end + 1;
    }
    return out;
}

// "[vehicle 1]" wherever it is in the text, between the marks below.
std::string vehicles_marked(const std::string& text)
{
    constexpr std::string_view OPEN = "[vehicle ";
    std::string out;
    size_t from = 0;
    while (true) {
        const size_t at = text.find(OPEN, from);
        if (at == std::string::npos) return out + text.substr(from);
        const size_t end = text.find_first_not_of("0123456789", at + OPEN.size());
        out += text.substr(from, at - from);
        if (end != std::string::npos && end > at + OPEN.size() && text[end] == ']') {
            out += '\x01' + text.substr(at, end + 1 - at) + '\x02';
            from = end + 1;
        } else {
            out += OPEN;
            from = at + OPEN.size();
        }
    }
}

GcsShell::Hooks Gcs::hooks()
{
    GcsShell::Hooks h;
    h.print = [this](std::string_view text, swash::Tone tone, swash::Span strong) {
        const std::string colour = tone == swash::Tone::Error   ? "\x1b[31m"
                                 : tone == swash::Tone::Warning ? "\x1b[33m" : "\x1b[0m";
        // Marked with characters plain() leaves none of, and coloured once the lines
        // have been broken, which counts what it is given.
        std::string line = plain(text.substr(0, strong.begin));
        if (strong.end > strong.begin)
            line += '\x01' + plain(text.substr(strong.begin, strong.end - strong.begin)) + '\x02';
        line += plain(text.substr(strong.end));
        std::string out = colour;
        for (const char c : wrapped(vehicles_marked(line), (size_t)term.cols())) {
            if (c == '\x01')      out += ACCENT_ESCAPE;
            else if (c == '\x02') out += colour;
            else                  out += c;
        }
        term.write(out + "\x1b[0m\n");
    };
    // Every critical command of the line, and every vehicle it goes to.
    h.confirm = [this](const swash::Confirmation& c) {
        std::string text;
        for (const swash::Confirmation::Item& item : c.items) {
            text += "Confirm " + item.action + ":";
            for (size_t i = 0; i < item.vehicles.size(); ++i)
                text += (i ? ", " : " ") + shell.label(item.vehicles[i]);
            text += '\n';
        }
        term.write("\x1b[33m" + wrapped(plain(text), (size_t)term.cols()) + "\x1b[0m");
        question = swash::Pending();
        return *question;
    };
    h.interlock_sent = [](VehicleId id, bool high) { interlock_latch(id, high); };
    h.script_folder  = [] { return save_dir("scripts"); };
    return h;
}

void echo(Gcs& g, const char* prompt, const std::string& line)
{
    g.term.write(std::string(PROMPT_ESCAPE) + prompt + "\x1b[0m " + plain(line) + "\n");
}

void run_gcs_line(Gcs& g)
{
    if (g.question) {
        // Enter alone is a yes, but only pressed anew: the field also reports it
        // repeating, and the press that entered the command may still be held.
        if (!ImGui::IsKeyPressed(ImGuiKey_Enter, false) &&
            !ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
            g.focus_input = true;
            return;
        }
        std::string said = text_lower(g.input);
        said.erase(std::remove(said.begin(), said.end(), ' '), said.end());
        echo(g, CONFIRM_PROMPT, g.input);
        g.answer(said.empty() || said == "y" || said == "yes");
        return;
    }
    if (g.shell.busy()) {   // the line stays in the field, to be entered again
        g.term.write("\x1b[31mThe last line is still running. CTRL-C stops it\x1b[0m\n");
        g.focus_input = g.to_bottom = true;
        return;
    }
    const std::string line = g.input;
    g.entered();
    echo(g, SWASH_PROMPT, line);
    g.shell.run(line);
}

// ── The panel ─────────────────────────────────────────────────────────────────

constexpr float HEAD_H = 22.0f, HEAD_GAP = 4.0f;

// The title, and the switch where there is something to switch to.
void draw_title(MavlinkSender* sender, const VehicleState& vs)
{
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImFont*      fm = g_font_micro ? g_font_micro : ImGui::GetFont();
    // Left out of a narrow panel, which has better use for the room.
    if (ImGui::GetContentRegionAvail().x >= 640.0f) {
        ui_tracked_text(ImGui::GetWindowDrawList(), fm, UI_SZ_MICRO,
                        { at.x, at.y + (HEAD_H - UI_SZ_MICRO) * 0.5f }, ui_col_accent(), "CONSOLE");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                             ui_tracked_width(fm, UI_SZ_MICRO, "CONSOLE") + 14.0f);
    }

    if (!has_shell(vs)) return;
    const bool px4 = px4_shown(vs);
    if (ui_tab_button("GCS##console_gcs", { 52.0f, HEAD_H }, !px4)) {
        s_px4_chosen = false;
        open_console(sender, vs);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("SWAin SHell: commands to any vehicle");
    ImGui::SameLine(0, HEAD_GAP);
    if (ui_tab_button("PX4##console_px4", { 52.0f, HEAD_H }, px4)) {
        s_px4_chosen = true;
        open_console(sender, vs);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("This vehicle's own shell");
    ImGui::SameLine(0, 10);
}

// The vehicle, and anything to be warned of, in what is left of the row before
// `limit`. Short of room the vehicle goes first, since the topbar names it too, and
// then the warning is cut to what is before its colon.
void header_text(const std::string& vehicle, ImVec4 warn_col, const char* warning, float limit)
{
    constexpr float SEP = 14.0f, END = 6.0f;
    const ImVec2 at   = ImGui::GetCursorPos();
    const float  room = limit - END - at.x;
    const float  y    = at.y + (HEAD_H - ImGui::GetTextLineHeight()) * 0.5f;
    const float  ww   = warning ? ImGui::CalcTextSize(warning).x : 0.0f;
    const float  vw   = ImGui::CalcTextSize(vehicle.c_str()).x;
    float x = at.x;
    if (vw + (warning ? SEP + ww : 0.0f) <= room) {
        ImGui::SetCursorPos({ x, y });
        ImGui::TextDisabled("%s", vehicle.c_str());
        x += vw + SEP;
    }
    if (!warning || room <= 0.0f) return;
    ImGui::SetCursorPos({ x, y });
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushClipRect(p, { p.x + room, p.y + HEAD_H }, true);
    const char* colon = std::strchr(warning, ':');
    const int   len   = ww > room && colon ? (int)(colon - warning) : (int)std::strlen(warning);
    ImGui::TextColored(warn_col, "%.*s", len, warning);
    ImGui::PopClipRect();
    if (ww > room && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", warning);
}

// COPY, CLEAR and ×, which end the row for both shells.
constexpr float HEAD_W = 68.0f, HEAD_W_X = 28.0f;
constexpr float HEAD_END = (HEAD_W + HEAD_GAP) * 2.0f + HEAD_GAP + HEAD_W_X;

void draw_header_end(Screen& st)
{
    if (ui_grid_button("COPY##console", { HEAD_W, HEAD_H }))
        ImGui::SetClipboardText(st.term.text().c_str());
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copies everything in the console");
    ImGui::SameLine(0, HEAD_GAP);
    if (ui_grid_button("CLEAR##console", { HEAD_W, HEAD_H })) {
        st.term.clear();
        st.filled = 0;
    }
    ImGui::SameLine(0, HEAD_GAP);
    if (ui_grid_button("\xc3\x97##console_shut", { HEAD_W_X, HEAD_H })) s_open = false;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Close  ( Esc )");
}

bool ctrl_c_button(bool enabled, const char* tip)
{
    ImGui::BeginDisabled(!enabled);
    const bool hit = ui_grid_button("CTRL-C##console", { HEAD_W, HEAD_H });
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tip);
    ImGui::SameLine(0, HEAD_GAP);
    return hit;
}

void draw_px4_header(ConsoleState& st, MavlinkSender* sender, const VehicleState& vs,
                     const std::string& vehicle_label, ImVec2 row, float right)
{
    using Shell = ConsoleState::Shell;
    constexpr float W_SHELL = 104.0f;

    const float controls = right - HEAD_END - HEAD_W - W_SHELL - HEAD_GAP * 2.0f;
    const bool  silent   = st.shell == Shell::Opening && ImGui::GetTime() - st.opened_at > NO_ANSWER_S;
    header_text(vehicle_label, silent ? col_warning() : col_armed(),
                silent ? "No answer from the vehicle's shell"
                       : vs.armed ? "ARMED: commands act at once" : nullptr, controls);

    ImGui::SetCursorPos({ controls, row.y });
    if (st.shell == Shell::Closed) {
        if (ui_grid_button("START SHELL###console_shell", { W_SHELL, HEAD_H })) {
            start_shell(st, sender, vs);
            st.focus_input = true;
        }
    } else if (ui_grid_button("END SHELL###console_shell", { W_SHELL, HEAD_H })) {
        sender->shell_close(vs.sysid, vs.compid);
        st.shell = Shell::Closed;
        st.term.write("\x1b[0m\n[shell closed]\n");
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The shell keeps running while this panel is shut.\n"
                          "Ending it gives the vehicle back the memory it uses.");
    ImGui::SameLine(0, HEAD_GAP);
    if (ctrl_c_button(st.shell != Shell::Closed, "Stops a command that keeps running, such as top")) {
        sender->shell_write(vs.sysid, vs.compid, INTERRUPT);
        st.focus_input = true;
    }
    draw_header_end(st);
}

void draw_gcs_header(Gcs& g, const std::string& vehicle_label, ImVec2 row, float right)
{
    const float controls = right - HEAD_END - HEAD_W - HEAD_GAP;
    header_text(vehicle_label.empty() ? "No vehicle" : vehicle_label, col_warning(),
                g.question ? "Needs confirming" : g.shell.busy() ? "Waiting" : nullptr,
                controls);

    ImGui::SetCursorPos({ controls, row.y });
    if (ctrl_c_button(g.shell.busy(), "Stops the line. What was already sent is not undone")) {
        g.answer(false);
        g.shell.cancel();
        g.focus_input = true;
    }
    draw_header_end(g);
}

// Heavier than the text whichever faces were found: without the bold one, the
// regular is drawn twice, a hair apart.
float draw_prompt(ImDrawList* dl, ImVec2 at, const char* text)
{
    ImFont* font = g_font_console_bold ? g_font_console_bold : ui_font_console();
    dl->AddText(font, TEXT_SZ, at, prompt_col(), text);
    if (!g_font_console_bold) dl->AddText(font, TEXT_SZ, { at.x + 0.7f, at.y }, prompt_col(), text);
    return font->CalcTextSizeA(TEXT_SZ, FLT_MAX, 0.0f, text).x;
}

// The field at the foot, with the shell's prompt inside it. True when Enter is pressed.
bool draw_input(Screen& st, const char* prompt, const char* hint, bool enabled)
{
    ImGui::BeginDisabled(!enabled);
    ImGui::PushFont(ui_font_console(), TEXT_SZ);

    // One box round both, so the field itself is drawn without one.
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1{ p0.x + ImGui::GetContentRegionAvail().x, p0.y + ImGui::GetFrameHeight() };
    ImDrawList*  dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, ImGui::GetColorU32(ImGuiCol_FrameBg), style.FrameRounding);
    const float prompt_w = draw_prompt(dl, { p0.x + style.FramePadding.x,
                                             p0.y + (p1.y - p0.y - TEXT_SZ) * 0.5f }, prompt);
    ImGui::SetCursorScreenPos({ p0.x + style.FramePadding.x + prompt_w, p0.y });
    for (const ImGuiCol c : { ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive,
                              ImGuiCol_NavCursor })
        ImGui::PushStyleColor(c, IM_COL32_BLACK_TRANS);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    if (st.focus_input && enabled) {
        ImGui::SetKeyboardFocusHere();
        st.focus_input = false;
    }
    ImGui::SetNextItemWidth(-1.0f);
    const bool entered = ImGui::InputTextWithHint(
        "##console_input", hint, st.input, sizeof(st.input),
        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory,
        &on_history, &st);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    const bool active = ImGui::IsItemActive();
    dl->AddRect(p0, p1, active ? prompt_col() : ImGui::GetColorU32(ImGuiCol_Border), style.FrameRounding,
                0, active ? FRAME_BORDER_BOLD : FRAME_BORDER_NORMAL);
    ImGui::PopFont();
    ImGui::EndDisabled();
    return entered;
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
    float x = 0.0f, w = 0.0f;
    center_view_span(x, w);   // as wide as the map
    ImGui::SetNextWindowPos({ x, screen.y - (h + gap) * ease });
    ImGui::SetNextWindowSize({ w, h });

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

        const ImVec2 row   = ImGui::GetCursorPos();
        const float  right = row.x + ImGui::GetContentRegionAvail().x;
        const bool   px4   = px4_shown(vs);
        draw_title(sender, vs);

        // Apart, or the field would carry its cursor and undo from one to the other.
        ImGui::PushID(px4 ? (int)vs.sysid : -1);
        const float input_h = TEXT_SZ + ImGui::GetStyle().FramePadding.y * 2.0f + ImGui::GetStyle().ItemSpacing.y;
        const auto  term_h  = [&] { return std::max(40.0f, ImGui::GetContentRegionAvail().y - input_h); };
        if (px4) {
            ConsoleState& st   = *s_state;
            draw_px4_header(st, sender, vs, vehicle_label, row, right);
            const bool closed = st.shell == ConsoleState::Shell::Closed;
            draw_terminal(st, term_h(), PX4_COLS, st.shell == ConsoleState::Shell::Open);
            if (draw_input(st, "pxh>", closed ? "press / to start the shell" : "press / to type a command", !closed)) {
                sender->shell_write(vs.sysid, vs.compid, std::string(st.input) + "\n");
                st.entered();
            }
        } else {
            draw_gcs_header(*s_gcs, vehicle_label, row, right);
            draw_terminal(*s_gcs, term_h(), SWASH_COLS, false);
            if (draw_input(*s_gcs, s_gcs->question ? CONFIRM_PROMPT : SWASH_PROMPT,
                           s_gcs->question ? "Enter to confirm, n to cancel"
                                           : "press / to type a command, such as help", true)) run_gcs_line(*s_gcs);
        }
        ImGui::PopID();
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
    if (s_gcs && s_gcs->question) s_gcs->answer(false);   // the first press says no
    else                          s_open = false;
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

void draw_console(Fleet& fleet, MavlinkSender* sender, const VehicleState& vs,
                  const std::string& vehicle_label, AppSettings& settings)
{
    if (!s_gcs) {
        s_gcs = std::make_unique<Gcs>(fleet);
        s_gcs->term.write("SWAin SHell. Type help for its commands.\n");
    }
    // A question nobody can see is not left open.
    if (s_gcs->question && (!s_open || px4_shown(vs))) s_gcs->answer(false);
    s_gcs->shell.poll();

    if (slash_pressed()) open_console(sender, vs);

    const float step = ImGui::GetIO().DeltaTime / SLIDE_S;
    s_shown = std::clamp(s_shown + (s_open ? step : -step), 0.0f, 1.0f);

    s_focused = false;   // unless the panel says otherwise
    if (s_shown <= 0.0f) draw_button(sender, vs);
    else                 draw_panel(sender, vs, vehicle_label, settings);
}
