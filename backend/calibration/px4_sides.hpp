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

#include <cstdint>
#include <string_view>

#include "backend/calibration/positions.hpp"   // AccelCalPos

// ─────────────────────────────────────────────────────────────────────────────
// PX4's side-by-side calibrations, followed from their STATUSTEXT.
//
// The accelerometer and the compass both go through commander's
// calibrate_from_orientation() (calibration_routines.cpp), so both narrate the
// six sides in the same "[cal] " lines:
//
//   [cal] pending: back front left right up down    ← sides still to do
//   [cal] down orientation detected                 ← resting on this one
//   [cal] Hold still, measuring down side           ← accelerometer
//   [cal] Rotate vehicle                            ← compass: turn it now
//   [cal] down side calibration: progress <12>      ← compass, on that side
//   [cal] down side done, rotate to a different side
//
// Sides are named for the face pointing down: "down" is level, "up" upside
// down, "front" nose down, "back" tail down. They are held as the matching
// AccelCalPos, which names the same six orientations of the airframe, so the
// panels can share the labels and the checklist.
//
// The verdict lines ("calibration done/failed/cancelled") are not handled
// here: what they mean, and which sensor they are about, is each
// calibration's own business.
// ─────────────────────────────────────────────────────────────────────────────

// True when `text` is one of PX4's calibration lines; `body` is then the rest
// of it, after "[cal]" and the spaces that follow.
bool px4_cal_body(std::string_view text, std::string_view& body);

// The number in "progress <N>", or -1 when the line has none.
int px4_cal_progress(std::string_view body);

class Px4SideTracker {
public:
    void reset() { done_mask_ = 0; current_ = AccelCalPos::None; rotating_ = false; }

    // Feed one line's body (see px4_cal_body). Returns true when it was about
    // the sides, whether or not it changed anything.
    bool feed(std::string_view body);

    // Every side, for a run that has finished well whatever was missed.
    void complete() { done_mask_ = 0x3f; current_ = AccelCalPos::None; rotating_ = false; }

    bool        done(AccelCalPos pos) const;
    int         done_count() const;
    // The side the vehicle is resting on and working through; None between.
    AccelCalPos current()  const { return current_; }
    // Compass only: the vehicle has asked to be turned about that side.
    bool        rotating() const { return rotating_; }

    // A side name ("down", "front", …) as the position it is; None otherwise.
    static AccelCalPos parse_side(std::string_view word);

private:
    uint8_t     done_mask_ = 0;     // bit (pos - 1) set once that side is done
    AccelCalPos current_   = AccelCalPos::None;
    bool        rotating_  = false;
};
