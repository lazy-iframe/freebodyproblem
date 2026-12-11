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

// The six orientations of the airframe the side-by-side calibrations ask for —
// ArduPilot's accelerometer routine, and PX4's accelerometer and compass
// routines (see px4_sides.hpp) — named and numbered as MAVLink's
// ACCELCAL_VEHICLE_POS has them. Defined in accel.cpp.

// ACCELCAL_VEHICLE_POS, with the two out-of-band results folded in.
enum class AccelCalPos : uint32_t {
    None     = 0,
    Level    = 1,
    Left     = 2,
    Right    = 3,
    NoseDown = 4,
    NoseUp   = 5,
    Back     = 6,
    Success  = 16777215,
    Failed   = 16777216,
};

// "LEVEL", "LEFT SIDE", … — a short label for a button, not the vehicle's own
// sentence. Returns nullptr for None and for the two result values.
const char* accel_cal_pos_label(AccelCalPos pos);

// The six orientations in the order ArduPilot asks for them, for a progress
// readout that can show what is still to come.
int         accel_cal_pos_count();
AccelCalPos accel_cal_pos_at(int index);          // 0-based; None if out of range
