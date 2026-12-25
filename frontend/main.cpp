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


// frontend/main.cpp
// Dear ImGui ground-control display for freebodyproblem.
// Owns: link thread (UDP/TCP/Serial), shared state, GLFW/ImGui lifecycle.
// Each telemetry panel lives in its own file under frontend/elements/ and frontend/components/.

// ── Platform socket abstraction ───────────────────────────────────────────────
// Sockets and serial ports live behind backend/link/link.cpp now; all this file
// still needs from the platform is the path to its own executable.
#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>   // GetModuleFileNameA / MAX_PATH
#else
#  include <unistd.h>    // readlink
#  include <climits>     // PATH_MAX
#  include <cstdlib>     // realpath
#  include <csignal>     // SIGPIPE
#endif
#ifdef __APPLE__
#  include <mach-o/dyld.h>   // _NSGetExecutablePath
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <cstdarg>

// App log (bottom bar)
#include "frontend/source/app_log.hpp"

// ImGui + GLFW + OpenGL
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>

// Backend
#include "backend/mavlink/parser/parser.hpp"
#include "backend/mavlink/sender/sender.hpp"
#include "backend/link/connection.hpp"
#include "backend/mavlink/timesync.hpp"
#include "backend/link/link.hpp"
#include "backend/vehicle/vehicle.hpp"
#include "backend/link/fleet.hpp"
#include "backend/mavlink/signing.hpp"
#include "backend/mavlink/tlog.hpp"
#include "frontend/source/cache_dir.hpp"
#include "frontend/source/offline_maps.hpp"
#include "frontend/source/gpu_info.hpp"

#include <filesystem>
#include "backend/mcp/mcp_server.hpp"

// Settings
#include "frontend/source/joystick.hpp"
#include "frontend/source/settings.hpp"
#include "frontend/source/mission_alt.hpp"
#include "frontend/source/terrain.hpp"
#include "frontend/source/terrain_clearance.hpp"

// Widgets
#include "frontend/source/app_icon.hpp"
#ifdef __APPLE__
#include "frontend/source/macos_window.hpp"
#endif
#include "frontend/source/theme.hpp"
#include "frontend/components/others/crt_overlay.hpp"
#include "frontend/components/others/glass.hpp"
#include "frontend/source/vehicle_ui_state.hpp"
#include "frontend/components/others/text_render.hpp"
#include "frontend/components/others/ui_kit.hpp"
#include "frontend/elements/topbar.hpp"
#include "frontend/components/map/map_view_3d.hpp"
#include "frontend/elements/sidebar_left.hpp"
#include "frontend/elements/console.hpp"
#include "frontend/elements/center_view.hpp"
#include "frontend/elements/sidebar_right.hpp"
#include "frontend/elements/swarm_view.hpp"
#include "frontend/components/map/map_view.hpp"
#include "frontend/source/video_player.hpp"
#include "frontend/components/others/splash_screen.hpp"
#include "frontend/components/others/mcp_approval.hpp"
#include "frontend/source/mission_pick.hpp"
#include "frontend/source/audio.hpp"
#include "frontend/source/plugin_host.hpp"

using Clock = std::chrono::steady_clock;

// ── Shared state ──────────────────────────────────────────────────────────────

// Every link and every vehicle behind them, each with its own thread. What used
// to be a single link thread writing a single VehicleState now lives here; this
// file keeps only the log and whichever vehicle the operator is looking at.
static Fleet g_fleet;

// The assistant's way in, when the operator has turned it on. Declared after
// the fleet it reads, so it is destroyed first.
static McpServer g_mcp(g_fleet);

bool                  gcs_mcp_listening()      { return g_mcp.running(); }
std::vector<McpClaim> gcs_mcp_claims()         { return g_mcp.claims(); }
void                  gcs_mcp_release_claims() { g_mcp.release_all_claims(); }


// Handed to the widgets when there is no vehicle. Every panel takes a
// MavlinkSender* unconditionally and always has, so the alternative is a null
// check at several dozen call sites for a case where the answer is always "do
// nothing". Nothing ever flushes this one, so commands aimed at a vehicle that
// is not there are discarded, which is what should happen to them.
static MavlinkSender g_null_sender;

// App console log — written from any thread, read by the UI.
//
// Its own mutex, not the one guarding vehicle state. Those used to be the same
// lock, which was harmless when one link thread wrote and one UI thread read.
// With a thread per vehicle all logging at once, sharing a lock with the UI's
// per-frame snapshot copy would make the log a convoy point.
static std::mutex              g_log_mtx;
static std::deque<std::string> g_app_log;
static constexpr size_t        APP_LOG_MAX = 200;

void gcs_log(const char* fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    {
        std::lock_guard<std::mutex> lk(g_log_mtx);
        if (g_app_log.size() >= APP_LOG_MAX) g_app_log.pop_front();
        g_app_log.push_back(buf);
    }
    fprintf(stderr, "[gcs] %s\n", buf);
}


// ── Asset resolution ──────────────────────────────────────────────────────────
//
// Fonts have to be found in three situations: from an installed package, from a
// portable directory sitting next to the binary, and from the source tree during
// development. Everything is resolved relative to the executable so the install
// prefix stays relocatable — a path baked in at build time only ever works on
// the machine that did the build.

static std::string executable_dir()
{
#ifdef _WIN32
    char buf[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameA(nullptr, buf, sizeof(buf));
    if (n == 0) return ".";
    const std::string p(buf, n);
#elif defined(__APPLE__)
    // The path the process was launched by, which may run through a symlink
    // (Homebrew's bin/, say); realpath() resolves it to where the binary and
    // its assets actually are.
    char raw[PATH_MAX] = {};
    uint32_t size = sizeof(raw);
    if (_NSGetExecutablePath(raw, &size) != 0) return ".";
    char buf[PATH_MAX] = {};
    const std::string p = realpath(raw, buf) ? buf : raw;
#else
    char buf[4096] = {};
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return ".";
    const std::string p(buf, static_cast<size_t>(n));
#endif
    const size_t slash = p.find_last_of("/\\");
    return (slash == std::string::npos) ? std::string(".") : p.substr(0, slash);
}

// The example plugin the app ships with, its source and the header, wherever
// this install keeps them; empty when it has none. Copied into the user's
// plugins folder the first time the app runs: see plugin_host_load().
static std::string find_bundled_plugins()
{
    const std::string exe = executable_dir();
    for (const std::string& c : { exe + "/../share/freebodyproblem/plugins",   // installed prefix
                                  exe + "/../Resources/plugins",               // macOS .app bundle
                                  exe + "/plugins" }) {                        // portable, and the build tree
        std::error_code ec;
        if (std::filesystem::is_directory(c, ec)) return c;
    }
    return {};
}

// First readable candidate wins; empty string when the asset is nowhere.
static std::string find_asset(const std::string& relative,
                              const char*        build_time_path)
{
    const std::string exe = executable_dir();
    std::vector<std::string> candidates = {
        exe + "/../share/freebodyproblem/" + relative,  // installed prefix
        exe + "/../Resources/" + relative,              // macOS .app bundle
        exe + "/" + relative,                           // portable, side-by-side
    };
    if (build_time_path && *build_time_path)
        candidates.emplace_back(build_time_path);       // source tree, dev build

    for (const std::string& c : candidates) {
        std::ifstream f(c, std::ios::binary);
        if (f.good()) return c;
    }
    return {};
}

// The stdio adapter is installed beside the GCS on every platform — /usr/bin
// from the .deb, the install's bin folder from the Windows installer, build/ in a dev
// tree — so its path is this executable's folder. Looked up once: it does not
// move while the GCS runs.
const std::string& gcs_mcp_adapter_path()
{
    static const std::string path = [] {
#ifdef _WIN32
        const std::string p = executable_dir() + "\\freebodyproblem-mcp.exe";
#else
        const std::string p = executable_dir() + "/freebodyproblem-mcp";
#endif
        std::ifstream f(p, std::ios::binary);
        return f.good() ? p : std::string();
    }();
    return path;
}

// ── Frame render ──────────────────────────────────────────────────────────────

static ConnectionRequest g_conn_req{};
static AppSettings       g_settings{};
static bool              g_close_req = false;
static MissionPickState  g_mission_pick{};

// Brings the MCP server in line with the SETTINGS tab, then does its per-frame
// work. Every frame rather than on some APPLY: a switch the operator flips off
// is off now, under whatever client is connected.
static void mcp_sync()
{
    static bool        applied_on = false;
    static int         applied_port = 0;
    static std::string applied_token;
    static McpPolicy   applied_policy;

    const bool want = g_settings.mcp_enabled;
    if (want && g_settings.mcp_token.empty()) {
        g_settings.mcp_token = mcp_generate_token();
        settings_save(g_settings);
    }

    McpPolicy policy;
    policy.actions_enabled = g_settings.mcp_actions_enabled;
    policy.auto_allow      = g_settings.mcp_auto_allow;
    policy.instructions    = g_settings.mcp_instructions;
    if (policy != applied_policy) {
        g_mcp.set_policy(policy);
        applied_policy = std::move(policy);
    }

    // Recorded as applied even when start() fails, so a taken port is reported
    // once rather than retried every frame. Changing the port tries again.
    if (want != applied_on ||
        (want && (g_settings.mcp_port != applied_port || g_settings.mcp_token != applied_token))) {
        if (want) {
            McpConfig cfg;
            cfg.port  = g_settings.mcp_port;
            cfg.token = g_settings.mcp_token;
            g_mcp.start(cfg);
        } else {
            g_mcp.stop();
        }
        applied_on    = want;
        applied_port  = g_settings.mcp_port;
        applied_token = g_settings.mcp_token;
    }

    if (g_mcp.running()) {
        g_mcp.pump();
        draw_mcp_approval(g_mcp);
    }

    // Drained even when stopped, so the last lines before a stop still land.
    for (const McpEvent& e : g_mcp.take_events())
        event_log_assistant(e.severity, e.text);
}

// Every vehicle the map draws, rebuilt each frame from the per-vehicle pump
// loop below. File scope only so the vector keeps its capacity across frames.
static std::vector<MapVehicle> g_map_fleet;

// The same fleet as the SWARM view draws it, filled only while that view is
// up — it holds a copy of every vehicle's state, which nothing else needs.
static std::vector<SwarmVehicle> g_swarm_fleet;

// ── Splash screen ─────────────────────────────────────────────────────────────
static ImFont* g_font_splash_title = nullptr;
static bool    g_splash_done       = false;
static double  g_splash_start      = -1.0;

static void render_ui()
{
    g_conn_req.requested          = false;
    g_conn_req.disconnect         = false;
    g_conn_req.disconnect_link_id = 0;
    g_conn_req.reboot_vehicle     = VehicleId{};
    g_conn_req.rename_vehicle     = VehicleId{};
    g_conn_req.signing_vehicle    = VehicleId{};
    g_close_req           = false;

    // The vehicle on screen. Held for the whole frame so that a link dropping on
    // another thread cannot destroy it midway through drawing it.
    std::shared_ptr<Vehicle> veh = g_fleet.active();

    VehicleSnapshot snap;
    if (veh) veh->snapshot(snap);
    plugin_host_set_active(veh, snap.state);

    // Bound to the names the panels below already use. An absent vehicle leaves
    // these default-constructed, which is exactly the disconnected screen.
    VehicleState& vs                = snap.state;
    auto&         params            = snap.params;
    auto&         stats             = snap.msg_stats;
    // snap.status_texts is deliberately not bound here: the event log is the
    // whole fleet's now, fed per vehicle by event_log_pump() below rather than
    // read off whichever vehicle happens to be on screen.
    const uint64_t total_msg        = snap.total_messages;
    const uint64_t total_bytes      = snap.total_bytes;
    const uint64_t errors           = snap.parse_errors;

    MavlinkSender* sender = veh ? &veh->sender() : &g_null_sender;

    std::deque<std::string> app_log;
    {
        std::lock_guard<std::mutex> lk(g_log_mtx);
        app_log = g_app_log;
    }

    const LinkStatus link_status = g_fleet.display_status();

    // Armed cue, counted in HEARTBEATs rather than seconds of wall clock. At
    // the 1 Hz ArduPilot sends them, every fifth beat is a beep about every
    // five seconds — but it is the vehicle's pulse being counted, so it carries
    // what a clock cannot: beeping that stops while the aircraft is still armed
    // means the link went, not that the vehicle disarmed.
    //
    // The count resets while disarmed, so arming beeps on its own heartbeat
    // instead of up to five beats later.
    {
        constexpr uint32_t ARMED_BEEP_EVERY = 5;   // heartbeats

        static uint32_t prev_beat   = 0;
        static uint32_t armed_beats = 0;

        if (vs.heartbeat_count != prev_beat) {
            prev_beat = vs.heartbeat_count;
            if (!vs.armed) {
                armed_beats = 0;
            } else {
                if (armed_beats % ARMED_BEEP_EVERY == 0)
                    gcs_tone(GcsTone::Armed);
                ++armed_beats;
            }
        }
    }

    // Link transitions are watched here rather than at the six places the link
    // thread sets a status: one edge, one tone, whatever the cause.
    {
        static LinkStatus prev_link = LinkStatus::Idle;
        const LinkStatus  now_link  = link_status;
        if (now_link != prev_link) {
            if (now_link == LinkStatus::Connected)
                gcs_tone(GcsTone::Success);
            else if (now_link == LinkStatus::Error ||
                     now_link == LinkStatus::Timeout)
                gcs_tone(GcsTone::Failure);
            prev_link = now_link;
        }
    }

    // First claim on Escape, ahead of the panels below that also act on it.
    console_keys();

    // Fullscreen feed hides both sidebars; the topbar stays, so link state,
    // arming and the annunciators never go away. Read before the centre view
    // draws, so a toggle takes effect on the next frame — the video window is
    // submitted after the sidebars and simply covers them in the meantime.
    const bool video_full = center_view_video_fullscreen();

    // Map fullscreen keeps the left sidebar and takes the right one's width,
    // giving the attitude and the event log back as an overlay in the map's
    // own corner. Read here for the same reason as the feed's above: a toggle
    // takes effect on the next frame, not halfway through this one.
    const bool map_full = center_view_map_fullscreen();

    // SWARM replaces both sidebars with the fleet view; read here for the same
    // reason as the two above.
    const bool swarm = center_view_swarm();

    // Before any panel draws: a calibration sweep records from the live stream,
    // not from whether its tab happens to be visible — and now, not from whether
    // its aircraft is the one on screen. Every vehicle is pumped, so a compass
    // calibration on one keeps advancing while the operator watches another.
    {
        const double now_s = ImGui::GetTime();
        const std::vector<LinkInfo> links_now = g_fleet.links();
        g_map_fleet.clear();
        g_swarm_fleet.clear();
        for (const auto& v : g_fleet.vehicles()) {
            VehicleSnapshot vsnap;
            v->snapshot(vsnap);
            ui_bind_vehicle(v->id());
            rc_tab_pump(&vsnap.state);
            sensors_tab_pump(&vsnap.state, vsnap.status_texts, now_s);
            console_pump(*v, vsnap.state);
            // Heard from means both: its link still up, and a heartbeat recent
            // enough. A link that errors out — the USB device vanishing under a
            // reboot — is known at once, long before the heartbeat goes stale.
            bool link_up = false;
            for (const auto& li : links_now)
                if (li.id == v->link_id()) {
                    link_up = (li.status == LinkStatus::Connected);
                    break;
                }
            event_log_pump(v->id(), v->number(), vsnap.state, vsnap.status_texts,
                           link_up && !v->stale(), v->sender().reboot_requests());
            map_track_pump(vsnap.state);

            // The map draws the whole fleet, and this loop is already holding
            // every vehicle's snapshot — so its list is built here rather than
            // by snapshotting all of them a second time further down.
            MapVehicle mv;
            mv.id      = v->id();
            mv.number  = v->number();
            const std::string vname = v->name();
            snprintf(mv.name, sizeof(mv.name), "%s", vname.c_str());
            mv.sysid   = v->sysid();   // from the id, so it is set before the first snapshot
            mv.lat     = vsnap.state.lat;
            mv.lon     = vsnap.state.lon;
            mv.has_pos = vsnap.state.has_global_pos;
            mv.heading = (float)vsnap.state.heading;
            mv.has_hdg = vsnap.state.has_vfr;
            mv.roll    = vsnap.state.roll;
            mv.pitch   = vsnap.state.pitch;
            mv.yaw     = vsnap.state.yaw;
            mv.has_att = vsnap.state.has_attitude;
            mv.active   = veh && (v->id() == veh->id());
            mv.home_lat = vsnap.state.home_lat;
            mv.home_lon = vsnap.state.home_lon;
            mv.has_home = vsnap.state.has_home;
            mv.alt_amsl = vsnap.state.alt_asl;
            mv.has_alt  = vsnap.state.has_global_pos;
            if (auto h = home_amsl(&vsnap.state)) {
                mv.home_alt_amsl = *h;
                mv.has_home_alt  = true;
            }
            mv.fence    = vsnap.state.fence_params;
            mv.checked  = swarm && swarm_is_checked(v->id());
            mv.mav_type = (uint8_t)vsnap.state.type;
            mv.armed    = vsnap.state.armed;
            g_map_fleet.push_back(mv);

            if (swarm)
                g_swarm_fleet.push_back({ v, std::move(vsnap.state), v->number(),
                                          link_up && !v->stale(), vname });
        }

        // Fleet::vehicles() comes out of a hash map, so the order changes as
        // vehicles come and go. Sorting by the display number keeps overlapping
        // labels stacked the same way from frame to frame.
        std::sort(g_map_fleet.begin(), g_map_fleet.end(),
                  [](const MapVehicle& a, const MapVehicle& b) {
                      return a.number < b.number;
                  });
        std::sort(g_swarm_fleet.begin(), g_swarm_fleet.end(),
                  [](const SwarmVehicle& a, const SwarmVehicle& b) {
                      return a.number < b.number;
                  });
    }

    // Forget the panel state of vehicles that have gone, so a link that is
    // disconnected and reopened does not inherit the last airframe's half-run
    // calibration or its staged RC edits.
    {
        // With each one's display number, which the event log's "VEHICLE 2
        // DISCONNECTED" needs and which is gone with the vehicle.
        static std::vector<std::pair<VehicleId, uint32_t>> known;
        std::vector<std::pair<VehicleId, uint32_t>> now_ids;
        for (const auto& v : g_fleet.vehicles()) now_ids.emplace_back(v->id(), v->number());

        for (const auto& [old_id, old_number] : known) {
            if (std::none_of(now_ids.begin(), now_ids.end(),
                             [&](const auto& n) { return n.first == old_id; })) {
                event_log_vehicle_gone(old_id, old_number);
                ui_forget_vehicle(old_id);
            }
        }
        known.swap(now_ids);
    }

    // Not tied to any panel: the stick keeps flying whatever is on screen.
    joystick_pump(g_fleet.vehicles());

    // Everything drawn from here on reads the vehicle on screen. Panels that
    // keep per-vehicle state look this up rather than holding a static of their
    // own — see source/vehicle_ui_state.hpp.
    ui_bind_vehicle(veh ? veh->id() : VehicleId{});

    // The callsign chip doubles as the vehicle switcher, so the topbar needs the
    // fleet as well as the vehicle it is drawing.
    const std::vector<VehicleChip> chips  = g_fleet.chips();
    VehicleId                      picked{};

    // In SWARM the topbar's ARM and INTERLOCK act on the checked vehicles; every
    // other number on it stays the focused vehicle's.
    const std::vector<FlightTarget> swarm_targets =
        swarm ? swarm_checked_targets(g_swarm_fleet) : std::vector<FlightTarget>{};

    draw_topbar(vs, stats, total_msg, total_bytes, errors, sender,
                link_status, &g_close_req, chips, g_fleet.active_id(), &picked,
                swarm ? &swarm_targets : nullptr);
    if (picked.valid()) g_fleet.set_active(picked);

    if (!video_full && !swarm)
        draw_sidebar_left(sender, &vs, &g_conn_req, link_status, &params, &g_settings,
                          &stats, &snap.tx_stats, &snap.tx_last_messages,
                          total_msg, total_bytes, errors,
                          g_fleet.links(), chips, g_fleet.active_id(),
                          &g_mission_pick);
    if (swarm) swarm_view_layout(g_swarm_fleet);
    draw_center_view(vs, sender, &g_mission_pick, &g_map_fleet);
    if (!video_full && !map_full && !swarm)
        draw_sidebar_right(vs, sender, &g_settings);

    if (swarm) {
        VehicleId focus{};
        draw_swarm_view(g_swarm_fleet, vs, sender, g_fleet.active_id(),
                        &g_settings, &focus);
        if (focus.valid()) g_fleet.set_active(focus);
    }

    // After the centre view, which is what puts it over the map.
    if (map_full)
        draw_map_overlay(vs, g_settings.hud_tapes_main);

    // Over all of the panels, in every layout.
    char vehicle_label[48] = "";
    if (veh) snprintf(vehicle_label, sizeof(vehicle_label), "(%u) SYS%u %s",
                      (unsigned)veh->number(), (unsigned)veh->sysid(), veh->name().c_str());
    draw_console(g_fleet, sender, vs, vehicle_label, g_settings);

    draw_joystick_live_banner();
}

// ── main ──────────────────────────────────────────────────────────────────────

int main()
{
#ifndef _WIN32
    // A TCP link whose far end has gone — a SITL stopped, a radio bridge
    // unplugged — makes the next send() raise SIGPIPE, whose default action
    // ends the process. Ignored, the send fails with EPIPE instead and the link
    // reports the error like any other. Windows has no such signal.
    signal(SIGPIPE, SIG_IGN);
#endif
    video_player_init();

    if (!glfwInit()) {
        fprintf(stderr, "glfwInit failed\n");
        return 1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    // Decorated on macOS, unlike everywhere else: AppKit will not zoom,
    // resize or take full screen a borderless window, so without its title
    // bar the window is stuck at whatever size and place it opened with. The
    // bar is coloured to match the top bar instead (platform/macos_window).
    glfwWindowHint(GLFW_DECORATED, GLFW_TRUE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#else
    glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
#endif

    // How a desktop environment ties this window back to its .desktop file, and
    // so to the installed icon. It matters most on Wayland, which has no
    // protocol for a client to hand over icon pixels at all: there the
    // compositor shows whatever the app id resolves to and nothing else, so an
    // app id that matches StartupWMClass in the desktop entry is the icon.
    //
    // Unguarded on purpose. These used to sit behind #ifdefs, which meant a
    // build against GLFW 3.3 dropped them silently and shipped a window the
    // compositor could not identify — the failure is invisible at compile time
    // and only shows up as a missing icon on someone else's desktop. The
    // CMakeLists now requires 3.4, so if either of these ever stops existing
    // the build should fail and say so.
    glfwWindowHintString(GLFW_WAYLAND_APP_ID,    "freebodyproblem");
    glfwWindowHintString(GLFW_X11_CLASS_NAME,    "freebodyproblem");
    glfwWindowHintString(GLFW_X11_INSTANCE_NAME, "freebodyproblem");

    GLFWwindow* window = glfwCreateWindow(1280, 720, "freebodyproblem", nullptr, nullptr);
    if (!window) {
        fprintf(stderr, "glfwCreateWindow failed\n");
        glfwTerminate();
        return 1;
    }

    {
        // Resolved the same way the fonts are, so this works from an install
        // prefix, from a portable directory, and from the build tree.
        std::vector<std::string> icons;
        for (int i = 0; i < APP_ICON_SIZE_COUNT; ++i) {
            char rel[64], built[512];
            snprintf(rel,   sizeof(rel),   "icons/freebodyproblem-%d.png",
                     APP_ICON_SIZES[i]);
            snprintf(built, sizeof(built), "%s/freebodyproblem-%d.png",
                     GCS_ICON_DIR, APP_ICON_SIZES[i]);
            std::string p = find_asset(rel, built);
            if (!p.empty()) icons.push_back(std::move(p));
        }
        app_set_window_icon(window, icons);
    }

    glfwMakeContextCurrent(window);
    // The window manager's close — the red button and Cmd-Q on macOS, Alt-F4
    // or the taskbar elsewhere — is turned back and handed to the top bar,
    // which treats it as a click on its own ×: it quits at once with no live
    // link and asks first with one. Quitting after the answer goes through
    // glfwSetWindowShouldClose(), which does not come back here.
    glfwSetWindowCloseCallback(window, [](GLFWwindow* w) {
        glfwSetWindowShouldClose(w, GLFW_FALSE);
        topbar_request_close();
    });

#ifdef __APPLE__
    // Before the zoom, so the window never shows a default grey bar.
    const ImVec4 tb0 = ui_topbar_bg();
    macos_match_titlebar(window, tb0.x, tb0.y, tb0.z);
#endif
    // On macOS this is the green button's zoom: the window fills the screen
    // between the menu bar and the Dock. Full screen proper is the green
    // button itself, or Ctrl-Cmd-F.
    glfwMaximizeWindow(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Load persisted settings and apply the saved theme
    settings_load(g_settings);
    signing::init((std::filesystem::path(settings_path()).parent_path() / "signing.json").string());
    joystick_init(&g_settings);
    map_view_set_tile_source(g_settings.tile_source());
    map_view_set_icon_style((MapIconStyle)g_settings.map_icon_style);
    set_terrain_clearance_m(g_settings.terrain_clearance_m);
    MavlinkSender::set_gcs_sysid((uint8_t)g_settings.gcs_sysid);
    save_dir_set(g_settings.save_dir);
    Tlog::set_dir(save_dir("tlogs"));
    offline_maps_set_root(save_dir("offline_maps"));
    center_view_video_init(&g_settings);
    g_fleet.set_names(g_settings.vehicle_names);
    Tlog::set_enabled(g_settings.tlog_enabled);
    terrain_set_source(g_settings.terrain_url, (TerrainEncoding)g_settings.terrain_encoding,
                       g_settings.terrain_attribution);
    if (!theme_lookup(g_settings, g_settings.active_theme, g_theme)) {
        // A name that no longer exists — a built-in theme dropped from the
        // build stays behind in settings.json. The defaults apply, so the name
        // is put back to match them: leaving it would label the selector with
        // a theme that is not the one on screen.
        g_theme = ThemeVars{};
        g_settings.active_theme = THEME_BUILTIN_NAME;
    }
    g_ui_rounded  = g_settings.rounded;
    g_ui_glass    = g_settings.glass;
    g_ui_radius   = g_settings.corner_radius;
    g_ui_blur     = g_settings.glass_blur;
    g_ui_clear    = g_settings.glass_transparency;
    g_ui_edge     = g_settings.glass_refraction;
    g_ui_glass_ok = glass_init();
    apply_global_theme(ImGui::GetStyle());

#ifdef GCS_FONT_PATH
    // Monospace throughout — columns of telemetry stay aligned frame to frame.
    // Latin-1 plus the punctuation the panels use: en/em dash, middot, arrows.
    static const ImWchar kGlyphRanges[] = {
        0x0020, 0x00FF,   // basic Latin + Latin-1 supplement (°, ·, ×)
        0x2010, 0x2027,   // dashes, quotes, ellipsis
        0x2190, 0x2199,   // arrows
        0x2264, 0x2265,   // ≤ ≥ (parameter ranges, fence ceiling)
        0x25A0, 0x25FF,   // geometric shapes (● ▶); a face without one shows "?"
        0,
    };
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    text_render_init(atlas, g_settings.text_subpixel);

    // Every face found is loaded, so Settings can switch between them without
    // touching the atlas; glyphs are only rasterized as they are drawn.
    const auto load_face = [&](UiFace face, const char* rel, const char* built) {
        const std::string path = find_asset(rel, built);
        if (path.empty()) return;
        UiFontSet set;
        set.ui    = atlas->AddFontFromFileTTF(path.c_str(), UI_SZ_BODY,  nullptr, kGlyphRanges);
        set.micro = atlas->AddFontFromFileTTF(path.c_str(), UI_SZ_MICRO, nullptr, kGlyphRanges);
        set.value = atlas->AddFontFromFileTTF(path.c_str(), 26.0f,       nullptr, kGlyphRanges);
        set.title = atlas->AddFontFromFileTTF(path.c_str(), 38.0f,       nullptr, kGlyphRanges);
        ui_face_register(face, set);
    };
    load_face(UiFace::GeistMono, "fonts/GeistMono-Regular.ttf", GCS_FONT_PATH);
    load_face(UiFace::Roboto,    "fonts/Roboto-Medium.ttf",     GCS_FONT_FALLBACK_PATH);
    load_face(UiFace::JetBrainsMono, "fonts/JetBrainsMono-Regular.ttf", GCS_FONT_CONSOLE_PATH);
    // The HUD's lettering. Fonts scale freely in this ImGui, so one size
    // serves every HUD size; without the file the HUD keeps the regular face.
    const std::string mono_bold = find_asset("fonts/GeistMono-Bold.ttf", GCS_FONT_BOLD_PATH);
    if (!mono_bold.empty())
        g_font_mono_bold = atlas->AddFontFromFileTTF(mono_bold.c_str(), UI_SZ_MICRO,
                                                     nullptr, kGlyphRanges);
    // The console's. Advances are whole pixels: its cells are drawn one at a time,
    // each on a whole pixel, and a fraction would space them unevenly.
    const auto load_console = [&](const char* rel, const char* built) -> ImFont* {
        const std::string path = find_asset(rel, built);
        if (path.empty()) return nullptr;
        ImFontConfig cfg;
        cfg.PixelSnapH = true;
        return atlas->AddFontFromFileTTF(path.c_str(), UI_SZ_CONSOLE, &cfg, kGlyphRanges);
    };
    g_font_console      = load_console("fonts/JetBrainsMono-Regular.ttf", GCS_FONT_CONSOLE_PATH);
    g_font_console_bold = load_console("fonts/JetBrainsMono-Bold.ttf", GCS_FONT_CONSOLE_BOLD_PATH);
    // The chosen face, else whichever was found. None found: FontDefault stays
    // null, so ImGui uses its built-in font rather than rendering nothing.
    g_font_splash_title = ui_face_select((UiFace)g_settings.ui_font).title;
#endif
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");
    gpu_info_capture();

    // Audio comes up after settings, so a saved mute is in force before the
    // first tone can play. No device is not a failure — audio_init() says so
    // once in the log and every later call is a no-op.
    audio_set_enabled(g_settings.audio_enabled);
    audio_set_volume (g_settings.audio_volume);
    audio_init();

    // Plugins are loaded here: last thing before the first frame, so one may
    // rename its button, open a device or start a worker with the video and
    // settings stack already up behind it. From the folder beside settings.json,
    // unless FBP_PLUGIN_DIR names another — which is how a plugin being worked
    // on is run straight out of its build folder.
    {
        const char* dev = std::getenv("FBP_PLUGIN_DIR");
        if (dev && *dev)
            plugin_host_load(dev, {});
        else
            plugin_host_load((std::filesystem::path(settings_path()).parent_path() / "plugins").string(),
                             find_bundled_plugins());
    }

    // An approved or allowed run_plugin lands here, on the UI thread, with the
    // same context the rail would build — but for the vehicle the assistant
    // named, which need not be the one on screen.
    g_mcp.set_plugin_runner([](int slot, Vehicle& v) {
        VehicleSnapshot snap;
        v.snapshot(snap);
        return plugin_run_button(slot, center_view_plugin_context(snap.state, &v.sender()));
    });

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        text_render_begin_frame();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        crt_begin_frame(g_settings);
        glass_begin_frame();

        render_ui();

        if (!g_splash_done) {
            if (g_splash_start < 0.0)
                g_splash_start = glfwGetTime();
            float elapsed = (float)(glfwGetTime() - g_splash_start);

            // Any key press or mouse click dismisses the splash early
            ImGuiIO& io = ImGui::GetIO();
            if (io.MouseClicked[0] || io.MouseClicked[1] || io.MouseClicked[2])
                g_splash_done = true;
            if (!g_splash_done) {
                for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k) {
                    if (ImGui::IsKeyPressed((ImGuiKey)k, false)) {
                        g_splash_done = true;
                        break;
                    }
                }
            }

            if (!g_splash_done)
                g_splash_done = draw_splash_screen(elapsed, g_font_splash_title);
        }

        mcp_sync();

        // Last thing drawn, so it lies over the splash and every popup too.
        draw_crt_overlay(g_settings);

#ifdef __APPLE__
        // Follows a theme change; a no-op otherwise.
        const ImVec4 tb = ui_topbar_bg();
        macos_match_titlebar(window, tb.x, tb.y, tb.z);
#endif

        if (g_close_req)
            glfwSetWindowShouldClose(window, GLFW_TRUE);

        signing::tick();

        if (g_conn_req.reboot_vehicle.valid()) {
            // Through the vehicle's own sender, addressed to its own autopilot:
            // the VEHICLES list reboots any aircraft, not the one on screen.
            for (const auto& v : g_fleet.vehicles()) {
                if (v->id() != g_conn_req.reboot_vehicle) continue;
                v->sender().reboot_autopilot(v->sysid(), v->compid());
                gcs_log("reboot requested for vehicle (%u) sys%u",
                        (unsigned)v->number(), (unsigned)v->sysid());
                break;
            }
        }

        if (g_conn_req.rename_vehicle.valid()) {
            // Fleet holds the name for the session; settings hold it for the next.
            const std::string name = g_conn_req.rename_to;
            const std::string key  = g_fleet.rename(g_conn_req.rename_vehicle, name);
            if (!key.empty()) {
                if (name.empty()) g_settings.vehicle_names.erase(key);
                else              g_settings.vehicle_names[key] = name;
                settings_save(g_settings);
            }
        }

        if (g_conn_req.signing_vehicle.valid()) {
            for (const auto& v : g_fleet.vehicles()) {
                if (v->id() != g_conn_req.signing_vehicle) continue;
                if (v->sender().setup_signing(v->sysid(), v->compid(), g_conn_req.signing_install))
                    gcs_log(g_conn_req.signing_install ? "signing: key sent to sys%u"
                                                       : "signing: told sys%u to stop signing",
                            (unsigned)v->sysid());
                break;
            }
        }

        if (g_conn_req.disconnect) {
            // The CONNECTION tab names the link to drop, since several are live
            // at once. Zero is the catch-all for anything that still asks for
            // "disconnect" without saying which.
            if (g_conn_req.disconnect_link_id != 0)
                g_fleet.disconnect(g_conn_req.disconnect_link_id);
            else
                g_fleet.disconnect_all();
            gcs_log("disconnected");
        } else if (g_conn_req.requested) {
            LinkConfig cfg;
            cfg.type = g_conn_req.type;
            cfg.port = g_conn_req.port;
            cfg.baud = g_conn_req.baud;
            strncpy(cfg.host,   g_conn_req.host,   sizeof(cfg.host)   - 1);
            strncpy(cfg.device, g_conn_req.device, sizeof(cfg.device) - 1);
            gcs_log("connecting: type=%d  host=%s  port=%d  dev=%s  baud=%d",
                    (int)cfg.type, cfg.host, cfg.port, cfg.device, cfg.baud);
            g_fleet.connect(cfg);
        }

        ImGui::Render();
        int fb_w, fb_h;
        glfwGetFramebufferSize(window, &fb_w, &fb_h);
        glViewport(0, 0, fb_w, fb_h);
        // In Rounded this is the backdrop the panels are laid out on.
        const ImVec4 back = ui_rounded() ? g_theme.bg_topbar : g_theme.bg_panel;
        glClearColor(back.x, back.y, back.z, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glass_render(ImGui::GetDrawData(), fb_w, fb_h);
        glfwSwapBuffers(window);
    }

    // Before the fleet: an assistant mid-request must not outlive the vehicles
    // it is reading.
    g_mcp.stop();

    // Links first, then the vehicles they were feeding: once no link thread is
    // running, nothing can push into a vehicle's inbox or reach for its sender.
    g_fleet.disconnect_all();

    settings_save(g_settings);

    signing::save_now();
    audio_shutdown();
    center_view_shutdown();   // stop video pipeline + delete GL texture
    map3d_shutdown();
    offline_maps_shutdown();
    map_view_shutdown();
    glass_shutdown();
    text_render_shutdown();
    terrain_shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    video_player_shutdown();
    return 0;
}
