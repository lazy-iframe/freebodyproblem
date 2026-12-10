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


#include "frontend/source/plugin_host.hpp"

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <dlfcn.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>

#include "backend/mavlink/sender/sender.hpp"
#include "backend/mavlink/timesync.hpp"
#include "backend/vehicle/firmware_profile.hpp"
#include "backend/vehicle/vehicle.hpp"
#include "frontend/source/app_log.hpp"
#include "lib/text.hpp"

namespace fs = std::filesystem;

namespace {

std::vector<PluginSlot> s_slots;

struct ClickHandler { std::string name; GcsVideoClickFn fn; void* user; };
struct BoxHandler   { std::string name; GcsVideoBoxFn   fn; void* user; };
std::vector<ClickHandler> s_clicks;
std::vector<BoxHandler>   s_boxes;

// The vehicle a call is for, on the thread making it: set for the length of a
// button or video handler, so what it sends goes where the call was aimed —
// which for a button pressed by an assistant need not be the vehicle on screen.
thread_local MavlinkSender*    t_call_sender  = nullptr;
thread_local const GcsVehicle* t_call_vehicle = nullptr;

// The vehicle on screen, for everything else: a plugin's own threads.
std::mutex               s_active_mtx;
std::shared_ptr<Vehicle> s_active;
GcsVehicle               s_active_state{};

void fill_vehicle(GcsVehicle& g, const VehicleState& vs)
{
    g = GcsVehicle{};
    g.size              = sizeof(GcsVehicle);
    g.has_heartbeat     = vs.has_heartbeat;
    g.sysid             = vs.sysid;
    g.compid            = vs.compid;
    g.armed             = vs.armed;
    g.type              = (uint8_t)vs.type;
    g.autopilot         = (uint8_t)vs.autopilot;
    g.gps_fix_type      = vs.gps_fix_type;
    g.satellites_vis    = vs.satellites_vis;
    g.has_attitude      = vs.has_attitude;
    g.has_global_pos    = vs.has_global_pos;
    g.has_gps_raw       = vs.has_gps_raw;
    g.has_vfr           = vs.has_vfr;
    g.has_sys_status    = vs.has_sys_status;
    g.battery_remaining = vs.battery_remaining;
    g.custom_mode       = vs.custom_mode;
    if (vs.has_heartbeat)
        std::snprintf(g.mode, sizeof(g.mode), "%s", text_upper(current_mode_name(vs)).c_str());
    g.lat         = vs.lat;
    g.lon         = vs.lon;
    g.alt_asl     = vs.alt_asl;
    g.alt_rel     = vs.alt_rel;
    g.roll        = vs.roll;
    g.pitch       = vs.pitch;
    g.yaw         = vs.yaw;
    g.heading     = (float)vs.heading;
    g.airspeed    = vs.airspeed;
    g.groundspeed = vs.groundspeed;
    g.climb       = vs.climb;
    g.throttle    = (float)vs.throttle;
    g.hdop        = vs.hdop;
    g.voltage_V   = vs.voltage_V;
    g.current_A   = vs.current_A;
    g.time_since_boot_s = vs.has_timesync
        ? (double)(timesync_monotonic_ns() + vs.time_offset_ns) / 1e9 : -1.0;
}

// ── The table ─────────────────────────────────────────────────────────────────

PluginSlot* slot_at(int32_t slot)
{
    if (slot < 0 || (size_t)slot >= s_slots.size()) return nullptr;
    return &s_slots[(size_t)slot];
}

void host_log(const char* text) { gcs_log("%s", text ? text : ""); }

int32_t host_add_button(const char* tag, const char* label, const char* tooltip,
                        GcsButtonFn fn, void* user)
{
    if (!fn) return -1;
    s_slots.push_back(PluginSlot{ tag && *tag ? tag : "?", label ? label : "",
                                  tooltip ? tooltip : "", false, fn, user });
    return (int32_t)s_slots.size() - 1;
}

void host_set_tag(int32_t slot, const char* tag)
{
    // An empty tag would draw an unlabelled plate, which reads as a bug rather
    // than a choice, so it keeps the tag it had.
    if (PluginSlot* s = slot_at(slot))
        if (tag && *tag) s->tag = tag;
}
void host_set_label(int32_t slot, const char* label)
{
    if (PluginSlot* s = slot_at(slot)) s->label = label ? label : "";
}
void host_set_tooltip(int32_t slot, const char* tooltip)
{
    if (PluginSlot* s = slot_at(slot)) s->tooltip = tooltip ? tooltip : "";
}
void host_set_engaged(int32_t slot, int32_t engaged)
{
    if (PluginSlot* s = slot_at(slot)) s->engaged = engaged != 0;
}
int32_t host_engaged(int32_t slot)
{
    const PluginSlot* s = slot_at(slot);
    return s && s->engaged;
}

void host_on_video_click(const char* name, GcsVideoClickFn fn, void* user)
{
    if (fn) s_clicks.push_back({ name ? name : "?", fn, user });
}
void host_on_video_box(const char* name, GcsVideoBoxFn fn, void* user)
{
    if (fn) s_boxes.push_back({ name ? name : "?", fn, user });
}

void    host_camera_start(const char* url)     { gcs_camera_start(url); }
void    host_camera_stop()                     { gcs_camera_stop(); }
int32_t host_camera_snapshot(const char* path) { return gcs_camera_snapshot(path); }

// Runs `send` on the sender the calling thread should use: the call's own, or
// failing that the vehicle on screen, held so it cannot go while it is used.
template <class Send>
int32_t with_sender(Send send)
{
    if (t_call_sender) return send(*t_call_sender);
    std::shared_ptr<Vehicle> v;
    {
        std::lock_guard<std::mutex> lk(s_active_mtx);
        v = s_active;
    }
    return v ? send(v->sender()) : 0;
}

int32_t host_command_long(uint8_t tsys, uint8_t tcomp, uint16_t command, const float p[7])
{
    if (!p) return 0;
    return with_sender([&](MavlinkSender& s) {
        s.command_long(tsys, tcomp, command, p[0], p[1], p[2], p[3], p[4], p[5], p[6]);
        return 1;
    });
}

int32_t host_send_message(uint32_t msgid, const void* payload, uint8_t len, int32_t crc_extra)
{
    if (!payload && len) return 0;
    return with_sender([&](MavlinkSender& s) {
        return (int32_t)s.send_message(msgid, static_cast<const uint8_t*>(payload), len, crc_extra);
    });
}

// As much of the struct as the plugin was built knowing about, which may be
// less than this app writes.
int32_t host_vehicle(GcsVehicle* out)
{
    if (!out || out->size < sizeof(uint32_t)) return 0;
    const uint32_t n = std::min<uint32_t>(out->size, sizeof(GcsVehicle));
    GcsVehicle g;
    if (t_call_vehicle) {
        g = *t_call_vehicle;
    } else {
        std::lock_guard<std::mutex> lk(s_active_mtx);
        if (!s_active) return 0;
        g = s_active_state;
    }
    g.size = n;
    std::memcpy(out, &g, n);
    return 1;
}

const GcsHost s_gcs_host = {
    GCS_PLUGIN_API_VERSION, sizeof(GcsHost),
    &host_log,
    &host_add_button, &host_set_tag, &host_set_label, &host_set_tooltip,
    &host_set_engaged, &host_engaged,
    &host_on_video_click, &host_on_video_box,
    &host_camera_start, &host_camera_stop, &host_camera_snapshot,
    &host_command_long, &host_send_message,
    &host_vehicle,
};

// ── Calls into a plugin ───────────────────────────────────────────────────────

// What a plugin is handed for one call, and the thread's target for its length.
struct Call {
    GcsVehicle vehicle;
    GcsContext ctx;

    Call(const PluginContext& pc, int slot)
    {
        fill_vehicle(vehicle, *pc.vehicle);
        ctx.size      = sizeof(GcsContext);
        ctx.slot      = slot;
        ctx.vehicle   = &vehicle;
        ctx.camera    = &pc.camera;
        ctx.connected = vehicle.has_heartbeat;
        ctx.tsys      = ctx.connected ? vehicle.sysid  : 1;
        ctx.tcomp     = ctx.connected ? vehicle.compid : 1;
        t_call_sender  = pc.sender;
        t_call_vehicle = &vehicle;
    }
    ~Call() { t_call_sender = nullptr; t_call_vehicle = nullptr; }
    Call(const Call&)            = delete;
    Call& operator=(const Call&) = delete;
};

// The header's own trampolines catch what a C++ plugin throws. This is for one
// that did not use them: letting it unwind through ImGui's frame would leave
// the draw list half-built and take the process with it.
template <class Fn>
void guarded(const std::string& what, Fn fn)
{
    try {
        fn();
    } catch (const std::exception& e) {
        gcs_log("%s threw: %s", what.c_str(), e.what());
    } catch (...) {
        gcs_log("%s threw", what.c_str());
    }
}

// ── Loading ───────────────────────────────────────────────────────────────────

bool is_library(const fs::path& p)
{
    const std::string ext = p.extension().string();
#ifdef _WIN32
    return ext == ".dll";
#else
    return ext == ".so" || ext == ".dylib";
#endif
}

// Never closed: a plugin's buttons point into it for the life of the process.
void* open_library(const std::string& path, std::string& err)
{
#ifdef _WIN32
    void* h = (void*)LoadLibraryA(path.c_str());
    if (!h) err = "error " + std::to_string(GetLastError());
#else
    void* h = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) { const char* e = dlerror(); err = e ? e : "unknown error"; }
#endif
    return h;
}

void* find_symbol(void* lib, const char* name)
{
#ifdef _WIN32
    return (void*)GetProcAddress((HMODULE)lib, name);
#else
    return dlsym(lib, name);
#endif
}

void load_one(const fs::path& path)
{
    const std::string name = path.filename().string();
    std::string err;
    void* lib = open_library(path.string(), err);
    if (!lib) {
        gcs_log("plugin %s not loaded: %s", name.c_str(), err.c_str());
        return;
    }
    auto version = reinterpret_cast<uint32_t (*)(void)>(find_symbol(lib, "gcs_plugin_api_version"));
    auto load    = reinterpret_cast<int (*)(const GcsHost*)>(find_symbol(lib, "gcs_plugin_load"));
    if (!version || !load) {
        gcs_log("plugin %s not loaded: not a plugin (no gcs_plugin_load)", name.c_str());
        return;
    }
    if (version() != GCS_PLUGIN_API_VERSION) {
        gcs_log("plugin %s not loaded: built for plugin API %u, this is %u \xe2\x80\x94 rebuild it "
                "against this version's fbp_plugin.h",
                name.c_str(), (unsigned)version(), (unsigned)GCS_PLUGIN_API_VERSION);
        return;
    }

    const size_t before = s_slots.size();
    int rc = -1;
    guarded("plugin " + name, [&] { rc = load(&s_gcs_host); });
    if (rc != 0) {
        // What it registered before giving up would point into a plugin that
        // said it is not there.
        s_slots.resize(before);
        gcs_log("plugin %s not loaded: it returned %d", name.c_str(), rc);
        return;
    }
    gcs_log("plugin %s loaded: %zu button(s)", name.c_str(), s_slots.size() - before);
}

} // namespace

void plugin_host_load(const std::string& user_dir, const std::string& bundled_dir)
{
    std::error_code ec;
    if (!fs::exists(user_dir, ec) && !bundled_dir.empty() && fs::is_directory(bundled_dir, ec)) {
        fs::create_directories(user_dir, ec);
        fs::copy(bundled_dir, user_dir, fs::copy_options::recursive, ec);
        if (ec) gcs_log("plugins: could not set up %s", user_dir.c_str());
        else    gcs_log("plugins: example plugin installed in %s", user_dir.c_str());
    }

    std::vector<fs::path> libs;
    for (const auto& e : fs::directory_iterator(user_dir, ec))
        if (e.is_regular_file(ec) && is_library(e.path())) libs.push_back(e.path());
    std::sort(libs.begin(), libs.end());
    for (const fs::path& p : libs) load_one(p);
}

void plugin_host_set_active(const std::shared_ptr<Vehicle>& vehicle, const VehicleState& vs)
{
    GcsVehicle g;
    fill_vehicle(g, vs);
    std::lock_guard<std::mutex> lk(s_active_mtx);
    s_active       = vehicle;
    s_active_state = g;
}

const std::vector<PluginSlot>& gcs_plugins() { return s_slots; }

bool plugin_run_button(int slot, const PluginContext& pc)
{
    if (slot < 0 || (size_t)slot >= s_slots.size()) return false;
    // Copied: a plugin may add a button from inside one, which moves the table.
    const PluginSlot s = s_slots[(size_t)slot];
    Call call(pc, slot);
    guarded("plugin " + s.label, [&] { s.fn(&call.ctx, s.user); });
    return true;
}

bool plugin_has_video_click() { return !s_clicks.empty(); }
bool plugin_has_video_box()   { return !s_boxes.empty(); }

// One handler failing does not cancel the others: the operator made a single
// gesture, and a broken listener is no reason for the working ones to miss it.
void plugin_video_click(const PluginContext& pc, const GcsVideoClick& click)
{
    Call call(pc, -1);
    for (size_t i = 0; i < s_clicks.size(); ++i) {
        const ClickHandler h = s_clicks[i];
        guarded("video click handler " + h.name, [&] { h.fn(&call.ctx, &click, h.user); });
    }
}

void plugin_video_box(const PluginContext& pc, const GcsVideoBox& box)
{
    Call call(pc, -1);
    for (size_t i = 0; i < s_boxes.size(); ++i) {
        const BoxHandler h = s_boxes[i];
        guarded("video box handler " + h.name, [&] { h.fn(&call.ctx, &box, h.user); });
    }
}
