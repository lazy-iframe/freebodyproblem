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


#include "frontend/source/terminal.hpp"

#include <algorithm>

#include <vterm.h>

#include "imgui.h"
#include "imgui_internal.h"   // ImTextCharToUtf8

namespace {

Terminal::Color color_in(const VTermColor& c)
{
    using Kind = Terminal::Color::Kind;
    if (VTERM_COLOR_IS_DEFAULT_FG(&c) || VTERM_COLOR_IS_DEFAULT_BG(&c)) return {};
    if (VTERM_COLOR_IS_INDEXED(&c)) return { Kind::Indexed, c.indexed.idx };
    return { Kind::Rgb, ((uint32_t)c.rgb.red << 16) | ((uint32_t)c.rgb.green << 8) | c.rgb.blue };
}

VTermColor color_out(const Terminal::Color& c, uint8_t default_flag)
{
    VTermColor v;
    vterm_color_rgb(&v, (uint8_t)(c.value >> 16), (uint8_t)(c.value >> 8), (uint8_t)c.value);
    if (c.kind == Terminal::Color::Kind::Indexed) vterm_color_indexed(&v, (uint8_t)c.value);
    if (c.kind == Terminal::Color::Kind::Default) v.type |= default_flag;
    return v;
}

Terminal::Cell cell_in(const VTermScreenCell& c)
{
    Terminal::Cell out;
    // All ones marks the second half of a double-width character.
    out.ch      = c.chars[0] == (uint32_t)-1 ? 0 : c.chars[0];
    out.fg      = color_in(c.fg);
    out.bg      = color_in(c.bg);
    out.reverse = c.attrs.reverse;
    return out;
}

// The bytes in the character that starts with `lead`, or 0 if none does.
size_t utf8_length(unsigned char lead)
{
    if (lead >= 0xC2 && lead <= 0xDF) return 2;
    if (lead >= 0xE0 && lead <= 0xEF) return 3;
    if (lead >= 0xF0 && lead <= 0xF4) return 4;
    return 0;
}

// Whether a full-length sequence is a character to print: not an overlong form,
// a surrogate, past the end of Unicode, or a C1 control.
bool utf8_printable(const std::string& seq)
{
    uint32_t cp = (unsigned char)seq[0] & (0xFFu >> (seq.size() + 1));
    for (size_t i = 1; i < seq.size(); ++i) cp = (cp << 6) | ((unsigned char)seq[i] & 0x3Fu);
    const uint32_t min = seq.size() == 2 ? 0xA0 : seq.size() == 3 ? 0x800 : 0x10000;
    return cp >= min && cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF);
}

} // namespace

struct Terminal::Callbacks {
    static int push_line(int cols, const VTermScreenCell* cells, void* user)
    {
        auto& t = *static_cast<Terminal*>(user);
        std::vector<Cell> row;
        row.reserve((size_t)cols);
        for (int i = 0; i < cols; ++i) row.push_back(cell_in(cells[i]));
        while (!row.empty() && row.back().ch == 0 && !row.back().reverse &&
               row.back().bg == Color{})
            row.pop_back();
        t.scrollback_.push_back(std::move(row));
        if (t.scrollback_.size() > SCROLLBACK_MAX) t.scrollback_.pop_front();
        return 1;
    }

    // The screen grew: the newest scrollback line comes back onto it.
    static int pop_line(int cols, VTermScreenCell* cells, void* user)
    {
        auto& t = *static_cast<Terminal*>(user);
        if (t.scrollback_.empty()) return 0;
        const std::vector<Cell>& row = t.scrollback_.back();
        for (int i = 0; i < cols; ++i) {
            const Cell c = i < (int)row.size() ? row[(size_t)i] : Cell{};
            VTermScreenCell& v = cells[i];
            v = VTermScreenCell{};
            v.chars[0]      = c.ch;
            v.width         = 1;
            v.attrs.reverse = c.reverse;
            v.fg            = color_out(c.fg, VTERM_COLOR_DEFAULT_FG);
            v.bg            = color_out(c.bg, VTERM_COLOR_DEFAULT_BG);
        }
        t.scrollback_.pop_back();
        return 1;
    }

    static int clear_scrollback(void* user)
    {
        static_cast<Terminal*>(user)->scrollback_.clear();
        return 1;
    }

    static const VTermScreenCallbacks* table()
    {
        static const VTermScreenCallbacks t = [] {
            VTermScreenCallbacks c{};
            c.sb_pushline = &push_line;
            c.sb_popline  = &pop_line;
            c.sb_clear    = &clear_scrollback;
            return c;
        }();
        return &t;
    }
};

Terminal::Terminal()
{
    vt_ = vterm_new(rows_, cols_);
    vterm_set_utf8(vt_, 1);
    // Answers to queries such as "where is the cursor" are dropped: the vehicle
    // would read them as typing.
    vterm_output_set_callback(vt_, [](const char*, size_t, void*) {}, nullptr);
    screen_ = vterm_obtain_screen(vt_);
    vterm_screen_set_callbacks(screen_, Callbacks::table(), this);
    reset();
}

Terminal::~Terminal() { vterm_free(vt_); }

void Terminal::reset()
{
    vterm_screen_reset(screen_, 1);
    // A line feed also returns to column 0. The shell writes bare "\n" into a
    // pipe, with no tty driver to add the "\r" a terminal expects.
    write("\x1b[20h");
}

void Terminal::write(std::string_view bytes)
{
    // Only whole, valid characters go through; anything else becomes "?". libvterm
    // gives U+0080 to U+009F a width of -1, and one at the left margin takes the
    // cursor off the screen. It also joins the halves of a character with an
    // escape sequence between them, so looking for those code points alone in the
    // bytes would miss some. A character cut short by the end of `bytes` waits in
    // partial_ for the rest.
    std::string clean;
    clean.reserve(bytes.size() + partial_.size());
    for (const char ch : bytes) {
        const unsigned char b = (unsigned char)ch;
        if (!partial_.empty()) {
            if ((b & 0xC0) == 0x80) {
                partial_ += ch;
                if (partial_.size() < utf8_length((unsigned char)partial_[0])) continue;
                clean += utf8_printable(partial_) ? partial_ : "?";
                partial_.clear();
                continue;
            }
            clean += '?';
            partial_.clear();
        }
        if (b < 0x80)                 clean += ch;
        else if (utf8_length(b) == 0) clean += '?';
        else                          partial_ = ch;
    }
    vterm_input_write(vt_, clean.data(), clean.size());
}

void Terminal::resize(int rows, int cols)
{
    rows = std::max(rows, 2);
    cols = std::max(cols, 2);
    if (rows == rows_ && cols == cols_) return;
    rows_ = rows;
    cols_ = cols;
    vterm_set_size(vt_, rows, cols);
    // libvterm leaves a saved cursor and a scroll region where they were, even off
    // the end of a screen that has shrunk, and using either then goes out of
    // bounds. So: save the cursor from where it is now, drop the side margins and
    // the region (which sends the cursor home), and put the cursor back.
    write("\x1b" "7" "\x1b[?69l" "\x1b[r" "\x1b" "8");
}

void Terminal::clear()
{
    reset();
    scrollback_.clear();
}

void Terminal::line(int index, std::vector<Cell>& out) const
{
    out.clear();
    if (index < 0 || index >= line_count()) return;
    if (index < (int)scrollback_.size()) {
        out = scrollback_[(size_t)index];
        return;
    }
    const int row = index - (int)scrollback_.size();
    for (int c = 0; c < cols_; ++c) {
        VTermScreenCell cell{};
        vterm_screen_get_cell(screen_, VTermPos{ row, c }, &cell);
        out.push_back(cell_in(cell));
    }
}

int Terminal::cursor_line() const
{
    VTermPos p{};
    vterm_state_get_cursorpos(vterm_obtain_state(vt_), &p);
    return (int)scrollback_.size() + p.row;
}

int Terminal::cursor_col() const
{
    VTermPos p{};
    vterm_state_get_cursorpos(vterm_obtain_state(vt_), &p);
    return p.col;
}

std::string Terminal::text() const
{
    std::string out;
    std::vector<Cell> cells;
    for (int i = 0; i < line_count(); ++i) {
        line(i, cells);
        std::string row;
        for (const Cell& c : cells) {
            char      utf8[5];
            const int n = c.ch ? ImTextCharToUtf8(utf8, c.ch) : 0;
            if (n > 0) row.append(utf8, (size_t)n);
            else       row += ' ';
        }
        row.erase(row.find_last_not_of(' ') + 1);
        out += row;
        out += '\n';
    }
    const size_t last = out.find_last_not_of('\n');
    out.erase(last == std::string::npos ? 0 : last + 1);
    return out;
}
