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

#include "backend/calibration/px4_sides.hpp"

#include <cstdlib>
#include <string>

namespace {

bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }
bool ends_with(std::string_view s, std::string_view p)
{
    return s.size() >= p.size() && s.substr(s.size() - p.size()) == p;
}
uint8_t bit(AccelCalPos p) { return (uint8_t)(1u << ((uint32_t)p - 1)); }

} // namespace

bool px4_cal_body(std::string_view text, std::string_view& body)
{
    if (!starts_with(text, "[cal]")) return false;
    body = text.substr(5);
    while (!body.empty() && body.front() == ' ') body.remove_prefix(1);
    return true;
}

int px4_cal_progress(std::string_view body)
{
    const size_t at = body.find("progress <");
    if (at == std::string_view::npos) return -1;
    const int pct = std::atoi(std::string(body.substr(at + 10)).c_str());
    return (pct >= 0 && pct <= 100) ? pct : -1;
}

AccelCalPos Px4SideTracker::parse_side(std::string_view w)
{
    // detect_orientation_str() in PX4's calibration_routines.cpp.
    if (w == "down")  return AccelCalPos::Level;
    if (w == "left")  return AccelCalPos::Left;
    if (w == "right") return AccelCalPos::Right;
    if (w == "front") return AccelCalPos::NoseDown;
    if (w == "back")  return AccelCalPos::NoseUp;     // tail down
    if (w == "up")    return AccelCalPos::Back;       // upside down
    return AccelCalPos::None;
}

bool Px4SideTracker::done(AccelCalPos pos) const
{
    if (pos == AccelCalPos::None || (uint32_t)pos > 6) return false;
    return done_mask_ & bit(pos);
}

int Px4SideTracker::done_count() const
{
    int n = 0;
    for (uint8_t m = done_mask_; m; m &= m - 1) ++n;
    return n;
}

bool Px4SideTracker::feed(std::string_view body)
{
    // The first word, for the lines that open with a side's name.
    const AccelCalPos first = parse_side(body.substr(0, body.find(' ')));

    if (starts_with(body, "pending:")) {
        // The authoritative list, repeated before every side. It resynchronises
        // the checklist after a lost line: whatever is not pending is done.
        uint8_t pending = 0;
        std::string_view rest = body.substr(8);
        while (!rest.empty()) {
            while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
            const std::string_view w = rest.substr(0, rest.find(' '));
            const AccelCalPos p = parse_side(w);
            if (p != AccelCalPos::None) pending |= bit(p);
            rest.remove_prefix(w.size());
        }
        done_mask_ = (uint8_t)(0x3f & ~pending);
        current_   = AccelCalPos::None;
        rotating_  = false;
        return true;
    }
    if (ends_with(body, "orientation detected") && first != AccelCalPos::None) {
        current_  = first;
        rotating_ = false;
        return true;
    }
    if (starts_with(body, "Hold still, measuring ")) {
        std::string_view w = body.substr(22);
        const AccelCalPos p = parse_side(w.substr(0, w.find(' ')));
        if (p != AccelCalPos::None) current_ = p;
        return true;
    }
    if (starts_with(body, "Rotate vehicle")) {
        rotating_ = true;
        return true;
    }
    if (first != AccelCalPos::None && body.find("side calibration") != std::string_view::npos) {
        // The compass's per-side progress: it is on this side and turning.
        current_  = first;
        rotating_ = true;
        return true;
    }
    if (first != AccelCalPos::None && body.find("side done") != std::string_view::npos) {
        done_mask_ |= bit(first);
        if (current_ == first) { current_ = AccelCalPos::None; rotating_ = false; }
        return true;
    }
    if (body.find("already completed") != std::string_view::npos ||
        starts_with(body, "detected motion") || starts_with(body, "detected rest") ||
        starts_with(body, "hold vehicle still")) {
        // Between sides: back on one it has, moving, or settling.
        current_  = AccelCalPos::None;
        rotating_ = false;
        return true;
    }
    return false;
}
