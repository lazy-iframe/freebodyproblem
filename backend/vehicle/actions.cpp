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


#include "backend/vehicle/actions.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <unordered_map>

#include <mavlink/ardupilotmega/mavlink.h>

#include "backend/link/fleet.hpp"
#include "backend/vehicle/firmware_profile.hpp"
#include "lib/geo.hpp"
#include "lib/text.hpp"

namespace {

// What counts as too close, between the path asked for and another armed vehicle
// or the point one is heading to. Generous next to GPS error, which on its own is
// a few metres each way.
constexpr double SEPARATION_H_M   = 10.0;
constexpr double SEPARATION_V_M   = 5.0;
constexpr double PATH_SAMPLE_M    = 2.0;     // how finely a path is walked
constexpr int    PATH_SAMPLES_MAX = 500;

struct Target { double lat, lon, amsl; };
std::mutex                                           s_targets_mtx;
std::unordered_map<VehicleId, Target, VehicleIdHash> s_targets;

} // namespace

bool find_mode(const VehicleState& vs,
               const std::function<bool(const std::string&, uint8_t)>& match, ModeChoice& out)
{
    if (!vs.available_modes.empty()) {
        for (const auto& m : vs.available_modes)
            if (m.user_selectable() && match(m.name, m.standard_mode)) {
                out = { m.custom_mode, m.standard_mode, m.name };
                return true;
            }
        return false;
    }
    for (const auto& m : firmware_profile(vs).fallback_modes(vs.type))
        if (match(m.label, 0)) {
            out = { m.custom_mode, 0, m.label };
            return true;
        }
    return false;
}

bool find_mode(const VehicleState& vs, const std::string& name, ModeChoice& out)
{
    return find_mode(vs, [&](const std::string& n, uint8_t) { return text_iequals(n, name); }, out);
}

bool find_mission_mode(const VehicleState& vs, ModeChoice& out)
{
    return find_mode(vs, [](const std::string& n, uint8_t standard) {
        return standard == MAV_STANDARD_MODE_MISSION ||
               text_iequals(n, "Auto") || text_iequals(n, "Mission");
    }, out);
}

bool find_pause_mode(const VehicleState& vs, ModeChoice& out)
{
    // A mode that holds position on its own, in order of preference. Not Loiter
    // first: ArduCopter's Loiter takes its climb rate from the throttle stick, and
    // with nobody on the sticks that stick is at the bottom — the copter descends
    // and lands. Seen in SITL. Hold (PX4, Rover) and Guided (ArduCopter, ArduPlane)
    // stay put without a pilot.
    for (const char* name : { "Hold", "Guided", "Loiter" })
        if (find_mode(vs, std::string(name), out)) return true;
    return false;
}

std::vector<std::string> selectable_mode_names(const VehicleState& vs)
{
    std::vector<std::string> out;
    if (!vs.available_modes.empty()) {
        for (const auto& m : vs.available_modes)
            if (m.user_selectable()) out.push_back(m.name);
    } else {
        for (const auto& m : firmware_profile(vs).fallback_modes(vs.type))
            out.push_back(m.label);
    }
    return out;
}

void note_goto_target(VehicleId id, double lat, double lon, double amsl)
{
    std::lock_guard<std::mutex> lk(s_targets_mtx);
    s_targets[id] = { lat, lon, amsl };
}

std::string separation_warning(const Fleet& fleet, const Vehicle& self, const VehicleState& vs,
                               double to_lat, double to_lon, double to_amsl)
{
    // Walks the path in PATH_SAMPLE_M steps and compares each point with the
    // others' positions — a straight line, which is what Guided flies, and
    // the others as they are now, not where they will be.
    if (!vs.has_global_pos) return {};
    const double from_lat = vs.lat, from_lon = vs.lon, from_amsl = vs.alt_asl;
    const double h_len = geo_distance_m(from_lat, from_lon, to_lat, to_lon);
    const double len   = std::sqrt(h_len * h_len + (to_amsl - from_amsl) * (to_amsl - from_amsl));
    const int    n     = (std::max)(1, (std::min)(PATH_SAMPLES_MAX, (int)std::ceil(len / PATH_SAMPLE_M)));

    struct Point { double lat, lon, amsl; std::string what; };
    std::vector<Point> others;
    std::unordered_map<VehicleId, Target, VehicleIdHash> targets;
    {
        std::lock_guard<std::mutex> lk(s_targets_mtx);
        targets = s_targets;
    }
    for (const auto& o : fleet.vehicles()) {
        if (o->id() == self.id()) continue;
        VehicleSnapshot snap;
        o->snapshot(snap);
        const VehicleState& os = snap.state;
        if (!os.armed || !os.has_global_pos) continue;
        const std::string name = "vehicle (" + std::to_string(o->number()) + ")";
        others.push_back({ os.lat, os.lon, os.alt_asl, name });
        auto t = targets.find(o->id());
        if (t != targets.end() && text_iequals(current_mode_name(os), "Guided"))
            others.push_back({ t->second.lat, t->second.lon, t->second.amsl,
                               "the point " + name + " is heading to" });
    }

    std::string out;
    for (const Point& p : others) {
        double best_h = 1e9, best_v = 1e9;
        for (int i = 0; i <= n; ++i) {
            const double f = (double)i / n;
            const double h = geo_distance_m(from_lat + f * (to_lat - from_lat),
                                        from_lon + f * (to_lon - from_lon), p.lat, p.lon);
            const double v = std::fabs(from_amsl + f * (to_amsl - from_amsl) - p.amsl);
            if (h < SEPARATION_H_M && v < SEPARATION_V_M && h + v < best_h + best_v) {
                best_h = h; best_v = v;
            }
        }
        if (best_h > 1e8) continue;
        char line[192];
        std::snprintf(line, sizeof line, "%sThis path passes %.0f m horizontally and %.0f m "
                      "vertically from %s.", out.empty() ? "" : " ", best_h, best_v, p.what.c_str());
        out += line;
    }
    return out;
}
