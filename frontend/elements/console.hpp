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
#include <string>

#include "backend/vehicle/vehicle.hpp"

struct AppSettings;
class Fleet;

// ── Console ───────────────────────────────────────────────────────────────────
//
// Two shells in a panel that slides up from the foot of the screen, over whatever
// is there: Swain Shell, whose commands this ground station carries out on any
// vehicle, and the system shell of the PX4 vehicle on screen. A button in the bottom right corner opens it, and so does
// "/" whenever no field is taking text.

// Feed a vehicle's terminal what its shell has printed. Run for every vehicle in
// the fleet each frame, so a command left running keeps its output while the
// panel is shut or another aircraft is on screen.
void console_pump(Vehicle& vehicle, const VehicleState& vs);

// Escape, unless a popup or a field elsewhere has it: shuts the panel, and is kept
// from whatever else it would do, such as leaving a fullscreen map. Call before
// anything is drawn.
void console_keys();

// The button and the panel, for the vehicle on screen. `vehicle_label` names it.
// Call every frame, after everything the panel lies over: a Swain Shell line goes on
// running while the panel is shut.
void draw_console(Fleet& fleet, MavlinkSender* sender, const VehicleState& vs,
                  const std::string& vehicle_label, AppSettings& settings);

// The button's height, for a panel that ends in that corner to stop above it.
constexpr float CONSOLE_BTN_H = 24.0f;

// How far a picture whose bottom right corner is at (right, bottom) has to keep
// its own corner text in from the right to clear the button; 0 if it is elsewhere.
float console_button_inset(float right, float bottom);
