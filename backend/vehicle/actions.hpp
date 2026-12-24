/**************************************************************************
 * Copyright (C) 2026  The Free Body Problem contributors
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
#include <functional>
#include <string>
#include <vector>

#include "backend/vehicle/vehicle.hpp"

class Fleet;

// What the assistant's tools and the console's commands both have to work out
// before they send anything, so that the two cannot come to differ.

// ── Modes ─────────────────────────────────────────────────────────────────────

// A mode the operator could pick. `standard` is its MAV_STANDARD_MODE, 0 for the
// fallback tables, which carry none.
struct ModeChoice {
    uint32_t    custom   = 0;
    uint8_t     standard = 0;
    std::string name;
};

// The first selectable mode `match` accepts, by its name and MAV_STANDARD_MODE.
bool find_mode(const VehicleState& vs,
               const std::function<bool(const std::string&, uint8_t)>& match, ModeChoice& out);
bool find_mode(const VehicleState& vs, const std::string& name, ModeChoice& out);   // any case

// The mode that flies the mission, and the one to pause it in.
bool find_mission_mode(const VehicleState& vs, ModeChoice& out);
bool find_pause_mode  (const VehicleState& vs, ModeChoice& out);

std::vector<std::string> selectable_mode_names(const VehicleState& vs);

// ── Keeping vehicles apart ────────────────────────────────────────────────────

// Remembers where a vehicle has been sent, for the check below. Any thread.
void note_goto_target(VehicleId id, double lat, double lon, double amsl);

// Would flying `self` straight from where it is to (lat, lon, amsl) bring it too
// close to another armed vehicle, or to the point another vehicle in Guided was last
// sent to? Returns the concerns, or "" for none. Advice, never a refusal.
std::string separation_warning(const Fleet& fleet, const Vehicle& self, const VehicleState& vs,
                               double to_lat, double to_lon, double to_amsl);
