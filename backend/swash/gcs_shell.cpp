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

#include "backend/swash/gcs_shell.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include <mavlink/ardupilotmega/mavlink.h>

#include "backend/link/fleet.hpp"
#include "backend/mavlink/param_encoding.hpp"
#include "backend/swash/scripts.hpp"
#include "backend/vehicle/actions.hpp"
#include "backend/vehicle/firmware_profile.hpp"
#include "backend/vehicle/kind.hpp"
#include "frontend/source/app_log.hpp"
#include "lib/mav_result.hpp"
#include "lib/text.hpp"
#include "swash/session.hpp"

using swash::Pending;
using Clock = std::chrono::steady_clock;

namespace {

// Past the last resend of a command sent to several vehicles; see BatchRetry.
constexpr std::chrono::milliseconds ANSWER_WAIT{ 3500 };
// A new mode, or being armed, shows in the next heartbeat, which may be a second away.
constexpr std::chrono::milliseconds STATE_WAIT{ 5000 };

constexpr double   TAKEOFF_MAX_M = 1000.0;
constexpr uint16_t AUX_MOTOR_INTERLOCK = 32;   // ArduPilot's RCn_OPTION number

constexpr const char* NO_ANSWER = "no answer. It may still have been received";

std::string number_text(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.7g", v);
    return b;
}

std::string param_text(const ParamEntry& p)
{
    char b[40];
    if (!param_is_integer(p.type)) return number_text(p.value);
    std::snprintf(b, sizeof b, "%lld", (long long)std::llround(p.value));
    return b;
}

VehicleState state_of(const Vehicle& v)
{
    VehicleSnapshot snap;
    v.snapshot(snap);
    return std::move(snap.state);
}

} // namespace

struct GcsShell::Impl {
    using Number = uint32_t;

    Fleet&                          fleet;
    Hooks                           hooks;
    std::optional<swash::Session>   session;

    // Who each number was when the line was entered. A number is handed on once its
    // vehicle has gone, and the line must not go on to the newcomer.
    std::map<Number, std::weak_ptr<Vehicle>> pinned;

    // A command waiting for its vehicle. `check` settles the reply once there is
    // something to say; at the deadline, `late` has the last word.
    struct Waiting {
        std::weak_ptr<Vehicle>                 vehicle;
        Pending                                reply;
        Clock::time_point                      deadline;
        std::function<void(Vehicle&, Pending&)> check, late;
    };
    std::vector<Waiting> waiting;

    // Swash hands over one statement's commands together, then waits. They go out
    // together too, so that several are sent as the batch they are.
    std::vector<std::function<void()>> outbox;

    Impl(Fleet& f, Hooks h) : fleet(f), hooks(std::move(h)) { session.emplace(host()); }

    // ── Vehicles ──────────────────────────────────────────────────────────────

    void pin_vehicles()
    {
        pinned.clear();
        for (const auto& v : fleet.vehicles()) pinned[v->number()] = v;
    }

    // The vehicle, if it is still in the fleet and being heard from.
    std::shared_ptr<Vehicle> find(Number n) const
    {
        const auto it = pinned.find(n);
        const std::shared_ptr<Vehicle> v = it == pinned.end() ? nullptr : it->second.lock();
        if (!v || v->stale()) return nullptr;
        for (const auto& f : fleet.vehicles())
            if (f == v) return v;
        return nullptr;
    }

    std::string label(Number n) const
    {
        std::string out = "(" + std::to_string(n) + ")";
        if (const auto v = find(n)) {
            out += " SYS" + std::to_string(v->sysid());
            const std::string name = v->name();
            if (!name.empty()) out += " " + name;
        }
        return out;
    }

    // ── Sending ───────────────────────────────────────────────────────────────

    using Send  = std::function<void(Vehicle&, const VehicleState&, Pending&)>;
    using Check = std::function<void(Vehicle&, Pending&)>;

    // Queues `send` for the vehicle, and logs it as `what`. It may fail there and
    // then; otherwise it leaves something in `waiting`.
    Pending queue(Number n, std::string what, Send send)
    {
        Pending reply;
        outbox.push_back([this, n, what = std::move(what), send = std::move(send), reply]() mutable {
            const auto v = find(n);
            if (!v) return reply.fail("it is no longer connected");
            const VehicleState vs = state_of(*v);
            send(*v, vs, reply);
            if (!reply.settled() || reply.ok())
                gcs_log("swash: %s \xe2\x86\x92 #%u", what.c_str(), (unsigned)n);
        });
        return reply;
    }

    void wait(Vehicle& v, const Pending& reply, std::chrono::milliseconds how_long,
              Check check, Check late = {})
    {
        for (const auto& f : fleet.vehicles())
            if (f.get() == &v)
                waiting.push_back({ f, reply, Clock::now() + how_long, std::move(check), std::move(late) });
    }

    // Refuses with the vehicle's verdict and `hint`. True if it did.
    static bool refused(const MavlinkSender::Ack& a, Pending& reply, const std::string& hint)
    {
        if (a.result == MAV_RESULT_ACCEPTED || a.result == MAV_RESULT_IN_PROGRESS) return false;
        reply.refuse(mav_result_text(a.result) + (hint.empty() ? "" : ". " + hint));
        return true;
    }

    // Sends a command and waits for its COMMAND_ACK.
    Pending command(Number n, std::string what, uint16_t cmd, std::string hint, Send send)
    {
        return queue(n, std::move(what), [this, cmd, hint, send](Vehicle& v, const VehicleState& vs, Pending& reply) {
            const uint32_t before = v.sender().last_ack(cmd).count;
            send(v, vs, reply);
            if (reply.settled()) return;
            wait(v, reply, ANSWER_WAIT, [cmd, before, hint](Vehicle& w, Pending& r) {
                const MavlinkSender::Ack a = w.sender().last_ack(cmd);
                if (a.count != before && !refused(a, r, hint)) r.accept();
            });
        });
    }

    // Changes mode, and waits until the vehicle says it is in it: what follows on
    // the line may be possible only there.
    Pending change_mode(Number n, std::string what, std::function<bool(const VehicleState&, ModeChoice&)> choose)
    {
        return queue(n, std::move(what), [this, choose](Vehicle& v, const VehicleState& vs, Pending& reply) {
            ModeChoice m;
            if (!choose(vs, m)) return reply.fail("it has no such mode");
            const FirmwareProfile& prof = firmware_profile(vs);
            const uint16_t cmd    = prof.encode_set_mode(m.custom, m.standard).command;
            const uint32_t before = v.sender().last_ack(cmd).count;
            send_set_mode(v.sender(), v.sysid(), v.compid(), prof, m.custom, m.standard);
            wait_for_state(v, reply, cmd, before, {}, "mode " + m.name,
                [m](const VehicleState& now) { return now.custom_mode == m.custom; },
                [](const VehicleState& now) { return "is still in " + current_mode_name(now); });
        });
    }

    // Waits until a command has been accepted and the vehicle's own state shows it.
    // `still` says what the state is instead, for when it never does.
    void wait_for_state(Vehicle& v, const Pending& reply, uint16_t cmd, uint32_t before,
                        const std::string& hint, const std::string& done,
                        std::function<bool(const VehicleState&)> reached,
                        std::function<std::string(const VehicleState&)> still)
    {
        wait(v, reply, STATE_WAIT,
            [cmd, before, hint, done, reached](Vehicle& w, Pending& r) {
                const MavlinkSender::Ack a = w.sender().last_ack(cmd);
                if (a.count == before || refused(a, r, hint)) return;
                if (reached(state_of(w))) r.accept(done);
            },
            [cmd, before, done, reached, still](Vehicle& w, Pending& r) {
                const VehicleState now = state_of(w);
                if (reached(now)) return r.accept(done);
                const bool acked = w.sender().last_ack(cmd).count != before;
                r.fail(acked ? "it accepted, but " + still(now) : std::string(NO_ANSWER));
            });
    }

    Pending set_armed(Number n, bool armed)
    {
        return queue(n, armed ? "arm" : "disarm", [this, armed](Vehicle& v, const VehicleState&, Pending& reply) {
            const uint32_t before = v.sender().last_ack(MAV_CMD_COMPONENT_ARM_DISARM).count;
            if (armed) v.sender().arm(v.sysid(), v.compid());
            else       v.sender().disarm(v.sysid(), v.compid());
            wait_for_state(v, reply, MAV_CMD_COMPONENT_ARM_DISARM, before,
                armed ? "The event log says why" : "A vehicle will not disarm in flight",
                armed ? "armed" : "disarmed",
                [armed](const VehicleState& now) { return now.armed == armed; },
                [](const VehicleState& now) {
                    return std::string(now.armed ? "is still armed" : "is still disarmed");
                });
        });
    }

    void warn_of_separation(Number n, const Vehicle& v, const VehicleState& vs,
                            double lat, double lon, double amsl) const
    {
        const std::string w = separation_warning(fleet, v, vs, lat, lon, amsl);
        if (w.empty()) return;
        gcs_log("swash: separation warning for #%u: %s", (unsigned)n, w.c_str());
        hooks.print("[vehicle " + std::to_string(n) + "] WARNING: " + w, swash::Tone::Error, {});
    }

    // ── Parameters ────────────────────────────────────────────────────────────

    // Asks for a parameter and hands on what comes back.
    void read_param(Vehicle& v, const std::string& name, const Pending& reply,
                    std::function<void(Vehicle&, Pending&, const ParamEntry&)> then)
    {
        v.watch_param(name);
        v.sender().request_param_read(v.sysid(), v.compid(), name.c_str());
        wait(v, reply, ANSWER_WAIT,
            [name, then](Vehicle& w, Pending& r) {
                if (const auto p = w.heard_param(name)) then(w, r, *p);
            },
            [name](Vehicle&, Pending& r) {
                r.fail("no answer. Does it have a parameter called " + name + "?");
            });
    }

    Pending report_param(Number n, const std::string& asked)
    {
        const std::string name = text_upper(asked);
        return queue(n, "report param " + name, [this, name](Vehicle& v, const VehicleState&, Pending& reply) {
            read_param(v, name, reply, [name](Vehicle&, Pending& r, const ParamEntry& p) {
                r.accept(name + " = " + param_text(p));
            });
        });
    }

    // Read first: PARAM_SET has to carry the parameter's type, and the table may not
    // have been fetched.
    Pending param_set(Number n, const std::string& asked, double value)
    {
        const std::string name = text_upper(asked);
        return queue(n, "param set " + name + " " + number_text(value),
            [this, name, value](Vehicle& v, const VehicleState&, Pending& reply) {
                read_param(v, name, reply, [this, name, value](Vehicle& w, Pending& r, const ParamEntry& was) {
                    if (const std::string why = cannot_hold(was, value); !why.empty()) return r.fail(why);
                    const float want = (float)value;
                    w.watch_param(name);
                    w.sender().set_param(w.sysid(), w.compid(), name.c_str(), want, was.type);
                    wait(w, r, ANSWER_WAIT,
                        [name, want](Vehicle& x, Pending& a) {
                            const auto p = x.heard_param(name);
                            if (p && p->value == want) a.accept(name + " = " + param_text(*p));
                        },
                        [name](Vehicle& x, Pending& a) {
                            const auto p = x.heard_param(name);
                            if (p) a.refuse("the vehicle has it at " + param_text(*p));
                            else   a.fail(NO_ANSWER);
                        });
                });
            });
    }

    static std::string cannot_hold(const ParamEntry& p, double value)
    {
        if (!param_is_integer(p.type)) return {};
        if (value != std::floor(value)) return std::string(p.param_id) + " takes whole numbers";
        if (std::fabs(value) > 16777216.0) return "that is too large to be sent exactly";
        return {};
    }

    // ── What can never be done ────────────────────────────────────────────────

    std::string unsupported(Number n, const swash::Action& action) const
    {
        const auto v = find(n);
        if (!v) return "it is no longer connected";
        VehicleSnapshot snap;
        v->snapshot(snap);
        const VehicleState& vs = snap.state;
        ModeChoice m;

        if (std::holds_alternative<swash::Interlock>(action))
            return firmware_profile(vs).aux_functions().supported
                 ? std::string() : "only ArduPilot has a motor interlock command";
        if (const auto* t = std::get_if<swash::Takeoff>(&action)) {
            const double h = std::get<swash::Number>(t->height.value).value;
            if (!(h > 0.0 && h <= TAKEOFF_MAX_M)) return "takeoff height is from 0 to 1000 m above home";
        }
        if (const auto* s = std::get_if<swash::SetMode>(&action)) {
            const std::string& name = std::get<std::string>(s->name.value);
            if (!find_mode(vs, name, m)) return "it has no mode \"" + name + "\"." + modes(vs);
        }
        if (const auto* w = std::get_if<swash::Wait>(&action); w && w->until) {
            const auto* r = std::get_if<swash::Reading>(&w->until->value);
            if (r && r->what == swash::Reading::What::Arrived &&
                (vs.type == MAV_TYPE_FIXED_WING || vehicle_kind(vs) == VehicleKind::Plane))
                return "a plane circles where it is sent and never stops there, so it cannot be said to have arrived";
            for (const std::string& name : swash::modes_named(*w->until))
                if (!find_mode(vs, name, m)) return "it has no mode \"" + name + "\"." + modes(vs);
        }
        if (const auto* a = std::get_if<swash::Mission>(&action))
            if (!(a->start ? find_mission_mode(vs, m) : find_pause_mode(vs, m)))
                return std::string(a->start ? "it has no mission mode." : "it has no mode to pause in.") + modes(vs);
        if (const auto* r = std::get_if<swash::Report>(&action)) return bad_name(r->param);
        if (const auto* s = std::get_if<swash::ParamSet>(&action)) {
            if (const std::string why = bad_name(s->name); !why.empty()) return why;
            const double value = std::get<swash::Number>(s->value.value).value;
            if (!(std::fabs(value) <= (double)std::numeric_limits<float>::max()))
                return "that value is too large for a parameter";
            const auto it = snap.params.find(text_upper(s->name));
            if (it != snap.params.end()) return cannot_hold(it->second, value);
        }
        return {};
    }

    static std::string bad_name(const std::string& name)
    {
        return name.size() <= 16 ? std::string() : "a parameter's name has at most 16 characters";
    }

    static std::string modes(const VehicleState& vs)
    {
        std::string out;
        for (const std::string& n : selectable_mode_names(vs)) out += (out.empty() ? " It has: " : ", ") + n;
        if (!vs.available_modes.empty() && !vs.modes_complete) out += " (still being fetched)";
        return out;
    }

    // ── Reports ───────────────────────────────────────────────────────────────

    std::string describe(Number n) const
    {
        const auto v = find(n);
        if (!v) return label(n);
        const VehicleState vs = state_of(*v);
        return label(n) + "  " + firmware_profile(vs).name() + "  " + current_mode_name(vs) +
               (vs.armed ? "  ARMED" : "  disarmed");
    }

    // Until PX4 has a home, its height above home is really its altitude.
    static bool height_known(const VehicleState& vs)
    {
        return vs.has_global_pos && takeoff_capability(vs).supported;
    }

    // Without a fix, ArduPilot sends zeros.
    static bool position_known(const VehicleState& vs)
    {
        return vs.has_global_pos && (vs.lat != 0.0 || vs.lon != 0.0);
    }

    // To a tenth, and never "-0.0".
    static double tenths(double v) { return std::round(v * 10.0) / 10.0 + 0.0; }

    static std::string battery_text(const VehicleState& vs)
    {
        char b[40];
        std::snprintf(b, sizeof b, "%.1f V", vs.voltage_V);
        return vs.battery_remaining < 0 ? std::string(b)
             : std::string(b) + " (" + std::to_string((int)vs.battery_remaining) + "%)";
    }

    static std::string report_text(const VehicleState& vs, swash::Report::What what)
    {
        using What = swash::Report::What;
        char b[96];
        switch (what) {
        case What::Status: return status_text(vs);
        case What::Mode:   return "mode " + current_mode_name(vs);
        case What::Armed:  return vs.armed ? "ARMED" : "disarmed";
        case What::Alt:
            if (!height_known(vs)) return "alt is not known";
            std::snprintf(b, sizeof b, "alt %.1f m above home", tenths(vs.alt_rel));
            return b;
        case What::Heading:
            if (!vs.has_vfr) return "heading is not known";
            std::snprintf(b, sizeof b, "heading %d deg", (int)vs.heading);
            return b;
        case What::Speed:
            if (!vs.has_vfr) return "speed is not known";
            std::snprintf(b, sizeof b, "speed %.1f m/s over the ground", vs.groundspeed);
            return b;
        case What::Battery:
            return vs.has_sys_status ? "battery " + battery_text(vs) : std::string("battery is not known");
        case What::Position:
            if (!position_known(vs)) return "position is not known";
            std::snprintf(b, sizeof b, "position lat %.7f lon %.7f", vs.lat, vs.lon);
            return b;
        case What::Param: break;   // asked of the vehicle; see report_param()
        }
        return {};
    }

    static std::string status_text(const VehicleState& vs)
    {
        char b[96];
        std::string out = std::string(vs.armed ? "ARMED" : "disarmed") + ", " + current_mode_name(vs);
        if (height_known(vs)) {
            std::snprintf(b, sizeof b, ", %.1f m above home", tenths(vs.alt_rel));
            out += b;
        }
        if (vs.has_vfr) {
            std::snprintf(b, sizeof b, ", %.1f m/s, heading %d", vs.groundspeed, (int)vs.heading);
            out += b;
        }
        if (position_known(vs)) {
            std::snprintf(b, sizeof b, ", at %.6f %.6f", vs.lat, vs.lon);
            out += b;
        }
        if (vs.has_gps_raw) {
            std::snprintf(b, sizeof b, ", %d satellites", (int)vs.satellites_vis);
            out += b;
        }
        if (vs.has_sys_status) out += ", " + battery_text(vs);
        return out;
    }

    // ── The host ──────────────────────────────────────────────────────────────

    swash::Host host()
    {
        swash::Host h;
        h.vehicles = [this] {
            std::vector<Number> out;
            for (const auto& [n, v] : pinned)
                if (find(n)) out.push_back(n);
            return out;
        };
        h.selected = [this]() -> std::optional<Number> {
            const auto v = fleet.active();
            if (!v || !find(v->number())) return std::nullopt;
            return v->number();
        };
        h.pose = [this](Number n) {
            swash::Pose p;
            const auto v = find(n);
            if (!v) return p;
            const VehicleState vs = state_of(*v);
            if (position_known(vs)) p.position = swash::Pose::Point{ vs.lat, vs.lon };
            if (height_known(vs))   p.height_m = vs.alt_rel;
            if (vs.has_vfr) p.heading_deg = vs.heading;
            return p;
        };
        h.readings = [this](Number n) {
            swash::Readings r;
            const auto v = find(n);
            if (!v) return r;
            const VehicleState vs = state_of(*v);
            if (height_known(vs)) r.height_m = vs.alt_rel;
            if (vs.has_vfr) {
                r.heading_deg = vs.heading;
                r.speed_mps   = vs.groundspeed;
                r.climb_mps   = vs.climb;
            }
            if (vs.has_sys_status && vs.battery_remaining >= 0) r.battery_percent = vs.battery_remaining;
            if (vs.has_heartbeat) r.armed = vs.armed;
            return r;
        };
        h.in_mode = [this](Number n, const std::string& name) -> std::optional<bool> {
            const auto v = find(n);
            if (!v) return std::nullopt;
            const VehicleState vs = state_of(*v);
            ModeChoice m;
            if (!vs.has_heartbeat || !find_mode(vs, name, m)) return std::nullopt;
            return vs.custom_mode == m.custom;
        };
        h.describe    = [this](Number n) { return describe(n); };
        h.unsupported = [this](Number n, const swash::Action& a) { return unsupported(n, a); };
        h.print       = hooks.print;
        h.confirm     = hooks.confirm;
        if (hooks.script_folder) {
            h.scripts = [this] { return scripts_in(hooks.script_folder()); };
            h.script  = [this](const std::string& name) { return script_read(hooks.script_folder(), name); };
        }

        h.arm    = [this](Number n) { return set_armed(n, true); };
        h.disarm = [this](Number n) { return set_armed(n, false); };
        h.interlock = [this](Number n, bool high) {
            return command(n, high ? "interlock high" : "interlock low", MAV_CMD_DO_AUX_FUNCTION, {},
                [this, high](Vehicle& v, const VehicleState&, Pending&) {
                    v.sender().do_aux_function(v.sysid(), v.compid(), AUX_MOTOR_INTERLOCK, high ? 2 : 0);
                    if (hooks.interlock_sent) hooks.interlock_sent(v.id(), high);
                });
        };
        h.takeoff = [this](Number n, double height) {
            return command(n, "takeoff " + number_text(height) + "m", MAV_CMD_NAV_TAKEOFF,
                "It has to be armed, and on ArduPilot in Guided",
                [this, n, height](Vehicle& v, const VehicleState& vs, Pending& reply) {
                    if (!send_takeoff(v.sender(), vs, (float)height))
                        return reply.fail(text_lower(takeoff_capability(vs).reason));
                    warn_of_separation(n, v, vs, vs.lat, vs.lon, vs.alt_asl - vs.alt_rel + height);
                });
        };
        h.land = [this](Number n) {
            return command(n, "land", MAV_CMD_NAV_LAND, {}, [](Vehicle& v, const VehicleState&, Pending&) {
                v.sender().command_long(v.sysid(), v.compid(), MAV_CMD_NAV_LAND,
                                        0.f, 0.f, 0.f, NAN, 0.f, 0.f, 0.f);
            });
        };
        h.return_to_launch = [this](Number n) {
            return command(n, "rtl", MAV_CMD_NAV_RETURN_TO_LAUNCH, {},
                [](Vehicle& v, const VehicleState&, Pending&) {
                    v.sender().return_to_launch(v.sysid(), v.compid());
                });
        };
        h.set_mode = [this](Number n, const std::string& name) {
            return change_mode(n, "mode " + name, [name](const VehicleState& vs, ModeChoice& m) {
                return find_mode(vs, name, m);
            });
        };
        h.mission_start = [this](Number n) {
            return change_mode(n, "mission start",
                [](const VehicleState& vs, ModeChoice& m) { return find_mission_mode(vs, m); });
        };
        h.mission_pause = [this](Number n) {
            return change_mode(n, "mission pause",
                [](const VehicleState& vs, ModeChoice& m) { return find_pause_mode(vs, m); });
        };
        h.go_to     = [this](Number n, const swash::GotoTarget& t) { return go_to(n, t); };
        h.param_set = [this](Number n, const std::string& name, double v) { return param_set(n, name, v); };
        h.report    = [this](Number n, const swash::Report& r) {
            if (r.what == swash::Report::What::Param) return report_param(n, r.param);
            const auto v = find(n);
            return v ? Pending::accepted(report_text(state_of(*v), r.what))
                     : Pending::failed("it is no longer connected");
        };
        return h;
    }

    Pending go_to(Number n, const swash::GotoTarget& t)
    {
        char what[96];
        std::snprintf(what, sizeof what, "goto %.7f %.7f alt %.1fm", t.lat, t.lon, t.height_m);
        const auto send = [this, n, t](Vehicle& v, const VehicleState& vs, Pending& reply) {
            const Capability can = firmware_profile(vs).position_target(vs);
            if (!can.supported) return reply.fail(text_lower(can.reason));
            const double amsl = vs.alt_asl - vs.alt_rel + t.height_m;
            warn_of_separation(n, v, vs, t.lat, t.lon, amsl);
            send_goto(v.sender(), vs, t.lat, t.lon, (float)t.height_m);
            note_goto_target(v.id(), t.lat, t.lon, amsl);
            // ArduPilot answers nothing to a position target.
            if (firmware_profile(vs).goto_method() == FirmwareProfile::GotoMethod::PositionTarget)
                reply.unacknowledged("goto sent. ArduPilot does not acknowledge it");
        };
        return command(n, what, MAV_CMD_DO_REPOSITION, "It has to be in Hold", send);
    }

    // ── Each frame ────────────────────────────────────────────────────────────

    // Sends what Swash has just asked for.
    void flush()
    {
        std::vector<std::function<void()>> out;
        out.swap(outbox);
        const MavlinkSender::BatchRetry retry(out.size() > 1);
        for (const auto& send : out) send();
    }

    void hear()
    {
        // Moved out first: a check may start another wait, which takes its place.
        std::vector<Waiting> now;
        now.swap(waiting);
        for (Waiting& w : now) {
            const std::shared_ptr<Vehicle> v = w.vehicle.lock();
            if (!v) { w.reply.fail("it is no longer connected"); continue; }
            const size_t mark = waiting.size();
            w.check(*v, w.reply);
            if (w.reply.settled() || waiting.size() != mark) continue;
            if (Clock::now() < w.deadline) { waiting.push_back(std::move(w)); continue; }
            if (w.late) w.late(*v, w.reply);
            if (!w.reply.settled()) w.reply.fail(NO_ANSWER);
        }
    }
};

GcsShell::GcsShell(Fleet& fleet, Hooks hooks)
    : impl_(std::make_unique<Impl>(fleet, std::move(hooks))) {}
GcsShell::~GcsShell() = default;

void GcsShell::run(std::string_view line)
{
    if (!impl_->session->busy()) impl_->pin_vehicles();
    impl_->session->run(line);
    impl_->flush();
}

void GcsShell::poll()
{
    impl_->hear();
    impl_->session->poll();
    impl_->flush();
}

void GcsShell::cancel()
{
    impl_->session->cancel();
    impl_->waiting.clear();
}

bool GcsShell::busy() const { return impl_->session->busy(); }

std::string GcsShell::label(uint32_t number) const { return impl_->label(number); }
