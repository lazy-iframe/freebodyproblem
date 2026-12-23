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


#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

struct VTerm;
struct VTermScreen;

// A terminal's screen and scrollback, without the drawing.
//
// libvterm does the emulation. PX4's programs need it: `top` and `uorb top`
// redraw in place with cursor moves and line erases, which a plain text log
// would show as rubbish.
class Terminal {
public:
    // How a cell's colour is given: the theme's own, one of the 256 palette
    // entries, or RGB (0xRRGGBB).
    struct Color {
        enum class Kind : uint8_t { Default, Indexed, Rgb } kind = Kind::Default;
        uint32_t value = 0;
        bool operator==(const Color& o) const { return kind == o.kind && value == o.value; }
    };
    struct Cell {
        uint32_t ch = 0;          // 0: blank
        Color    fg, bg;
        bool     reverse = false;
    };

    Terminal();
    ~Terminal();
    Terminal(const Terminal&)            = delete;
    Terminal& operator=(const Terminal&) = delete;

    void write(std::string_view bytes);
    void resize(int rows, int cols);
    void clear();                       // the screen and the scrollback

    int rows() const { return rows_; }
    int cols() const { return cols_; }

    // Lines run from the oldest in the scrollback to the foot of the screen.
    int  line_count() const { return (int)scrollback_.size() + rows_; }
    void line(int index, std::vector<Cell>& out) const;

    int cursor_line() const;
    int cursor_col()  const;

    // All of it as plain text, trailing blanks removed.
    std::string text() const;

private:
    struct Callbacks;                   // libvterm's, in the .cpp
    friend struct Callbacks;

    void reset();

    static constexpr size_t SCROLLBACK_MAX = 5000;   // lines

    int          rows_ = 24, cols_ = 80;
    std::string  partial_;              // see write()
    VTerm*       vt_     = nullptr;
    VTermScreen* screen_ = nullptr;
    std::deque<std::vector<Cell>> scrollback_;
};
