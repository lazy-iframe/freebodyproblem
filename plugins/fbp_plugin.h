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


/* fbp_plugin.h — the whole of what a Free Body Problem plugin is built against.
 *
 * A plugin is a shared library the ground station loads at startup from the
 * plugins folder beside its settings.json:
 *
 *     Linux, macOS   ~/.config/freebodyproblem/plugins
 *     Windows        %APPDATA%\freebodyproblem\plugins
 *
 * It needs this one header and nothing else of the app's: no source tree, no
 * MAVLink headers, no ImGui. In C++, the whole of a plugin can be
 *
 *     #include "fbp_plugin.h"
 *
 *     GCS_PLUGIN(shutter, "SHT", "SHUTTER", "Trigger the camera shutter once")
 *     {
 *         if (!ctx.connected) { gcs_log("shutter: no link"); return; }
 *         ctx.sender->command_long(ctx.tsys, ctx.tcomp, 203,   // DO_DIGICAM_CONTROL
 *                                  0, 0, 0, 0, 1, 0, 0);
 *     }
 *
 * built with
 *
 *     g++ -std=c++17 -shared -fPIC shutter.cpp -o shutter.so          (Linux)
 *     clang++ -std=c++17 -shared -fPIC shutter.cpp -o shutter.dylib   (macOS)
 *     cl /std:c++17 /LD /EHsc shutter.cpp                             (Windows)
 *
 * and dropped in that folder. Libraries load in file-name order, and their
 * buttons appear in that order down the rail.
 *
 * The first half of this file is the interface itself, in C: plain structs and
 * one table of functions the app hands the plugin. That is all that crosses
 * between the two, which is what lets a plugin be built with any compiler and
 * outlive app updates. The second half is C++ convenience on top of it — the
 * GCS_PLUGIN macros — and compiles into the plugin, not the app.
 *
 * Threading: buttons, video handlers and startup hooks run on the app's UI
 * thread, inside the frame that triggered them, so one that blocks freezes the
 * ground station. Long work belongs on a thread the plugin starts and owns.
 * From such a thread only the functions marked "any thread" may be called.
 *
 * A plugin runs inside the app, with everything that implies: a crash in it is
 * a crash of the ground station.
 */

#ifndef FBP_PLUGIN_H
#define FBP_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

/* Raised when the interface changes in a way an older plugin cannot survive.
 * The app refuses a plugin built for another version, and says so in its log.
 * Fields added to the end of a struct do not raise it: each struct that may
 * grow carries its own size. */
#define GCS_PLUGIN_API_VERSION 1

#ifdef _WIN32
#  define GCS_PLUGIN_EXPORT __declspec(dllexport)
#else
#  define GCS_PLUGIN_EXPORT __attribute__((visibility("default"), used))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ── The vehicle ──────────────────────────────────────────────────────────────
 *
 * What the topbar and the HUD show of one vehicle, as plain numbers. A field
 * the vehicle has not reported yet is zero; the has_* flags say which groups
 * have arrived. */
typedef struct GcsVehicle {
    uint32_t size;               /* sizeof(GcsVehicle) as its writer knew it */

    uint8_t  has_heartbeat;      /* a vehicle is there at all */
    uint8_t  sysid, compid;      /* of its autopilot */
    uint8_t  armed;
    uint8_t  type;               /* MAV_TYPE */
    uint8_t  autopilot;          /* MAV_AUTOPILOT */
    uint8_t  gps_fix_type;       /* GPS_FIX_TYPE: 0-1 none, 2 2D, 3 3D, 4 DGPS, 5 RTK float, 6 RTK fixed */
    uint8_t  satellites_vis;

    uint8_t  has_attitude, has_global_pos, has_gps_raw, has_vfr, has_sys_status;
    int8_t   battery_remaining;  /* percent, -1 unknown */
    uint8_t  reserved_[2];

    uint32_t custom_mode;        /* the flight stack's own mode number */
    char     mode[24];           /* its name as the topbar shows it, "STABILIZE" */

    double   lat, lon;           /* degrees */
    float    alt_asl, alt_rel;   /* metres above sea level, and above home */

    float    roll, pitch, yaw;   /* radians */
    float    heading;            /* degrees, 0-359 */
    float    airspeed, groundspeed, climb;   /* m/s */
    float    throttle;           /* percent */

    float    hdop;
    float    voltage_V, current_A;

    double   time_since_boot_s;  /* the vehicle's own clock; negative when unknown */
} GcsVehicle;

/* The video feed as the centre view has it. */
typedef struct GcsCamera {
    uint32_t    size;
    uint8_t     streaming;       /* the pipeline is up and delivering frames */
    const char* url;             /* the configured source, "" when never set */
    int32_t     frame_w, frame_h;/* of the last decoded frame, 0 when not streaming */
} GcsCamera;

/* What a button or a video handler is handed. Valid for the length of the call:
 * copy what is to be kept. */
typedef struct GcsContext {
    uint32_t          size;
    int32_t           slot;      /* the button running, -1 for a video event */
    const GcsVehicle* vehicle;   /* never null */
    const GcsCamera*  camera;    /* never null */
    uint8_t           connected; /* a heartbeat has been seen: tsys and tcomp are real */
    uint8_t           tsys;      /* target system id, 1 when not connected */
    uint8_t           tcomp;     /* target component id */
} GcsContext;

/* ── Video events ─────────────────────────────────────────────────────────────
 *
 * A point on the feed, two ways, because payloads disagree about which they
 * want: u and v run 0..1 across the frame from its top-left, and x and y are
 * the same point in decoded-frame pixels. Neither is in window space: the
 * letterboxing round the picture is already accounted for. */
typedef struct GcsVideoPoint { float u, v; int32_t x, y; } GcsVideoPoint;
typedef struct GcsVideoClick { GcsVideoPoint at;       int32_t frame_w, frame_h; } GcsVideoClick;
typedef struct GcsVideoBox   { GcsVideoPoint min, max; int32_t frame_w, frame_h; } GcsVideoBox;

typedef void (*GcsButtonFn)(const GcsContext* ctx, void* user);
typedef void (*GcsVideoClickFn)(const GcsContext* ctx, const GcsVideoClick* click, void* user);
typedef void (*GcsVideoBoxFn)(const GcsContext* ctx, const GcsVideoBox* box, void* user);

/* ── What the app does for a plugin ───────────────────────────────────────────
 *
 * Handed to gcs_plugin_load() and good for the life of the process. Strings
 * passed in are copied; none passed out is to be freed. "UI thread" means from
 * inside a button, a video handler or gcs_plugin_load() itself. */
typedef struct GcsHost {
    uint32_t api_version;        /* GCS_PLUGIN_API_VERSION of the app */
    uint32_t size;               /* sizeof(GcsHost) as the app knows it */

    /* A line in the event log. Any thread. */
    void (*log)(const char* text);

    /* ── Buttons. UI thread. ── */

    /* A square button on the rail: `tag` is the 1-3 characters inside it,
     * `label` the caption under it, `tooltip` the hover text or null. Returns
     * its slot, which the calls below take. */
    int32_t (*add_button)(const char* tag, const char* label, const char* tooltip,
                          GcsButtonFn fn, void* user);
    void    (*set_tag)(int32_t slot, const char* tag);
    void    (*set_label)(int32_t slot, const char* label);
    void    (*set_tooltip)(int32_t slot, const char* tooltip);
    /* An engaged button holds the ARMED red: it says the plugin is doing
     * something now. Nothing infers it; clear it when the work stops. */
    void    (*set_engaged)(int32_t slot, int32_t engaged);
    int32_t (*engaged)(int32_t slot);

    /* ── Video. UI thread. ── */

    /* A click on the feed, and a click dragged into a box. Every handler
     * registered runs; `name` is only for the log. */
    void    (*on_video_click)(const char* name, GcsVideoClickFn fn, void* user);
    void    (*on_video_box)(const char* name, GcsVideoBoxFn fn, void* user);
    /* Point the feed at rtsp://… or udp://host:port, replacing what is playing. */
    void    (*camera_start)(const char* url);
    void    (*camera_stop)(void);
    /* The frame on screen as a PNG. A relative path lands in the snapshots
     * folder of the operator's save folder. 0 when nothing is streaming or the
     * file could not be written. */
    int32_t (*camera_snapshot)(const char* path);

    /* ── MAVLink. Any thread. ──
     *
     * Inside a button or a video handler these go to the vehicle the call is
     * for; from anywhere else, to the vehicle on screen. Each returns 0 when
     * there is no vehicle to send to. Frames are numbered, signed and logged
     * like the app's own. */

    /* Any MAV_CMD as a COMMAND_LONG; `params` is its seven. */
    int32_t (*command_long)(uint8_t tsys, uint8_t tcomp, uint16_t command,
                            const float params[7]);
    /* Any message at all: its id and its payload as it goes on the wire
     * (little-endian, fields in the order MAVLink's generated headers pack
     * them — the bytes mavlink_msg_*_encode() leaves in the message). The app
     * adds the header, the checksum and the signature. `crc_extra` is the
     * message's CRC seed, or -1 to have the app look it up; a message the
     * app's dialect (ardupilotmega) does not define has to bring its own. */
    int32_t (*send_message)(uint32_t msgid, const void* payload, uint8_t len,
                            int32_t crc_extra);

    /* The vehicle as of the last frame drawn: set out->size to
     * sizeof(GcsVehicle) first. Returns 0 when there is none. Any thread. */
    int32_t (*vehicle)(GcsVehicle* out);
} GcsHost;

#ifdef __cplusplus
} /* extern "C" */
#endif

/* ── What a plugin exports ────────────────────────────────────────────────────
 *
 * Two functions, which the C++ half below writes for you. A plugin in C, or in
 * anything else that can export them, defines them itself:
 *
 *     uint32_t gcs_plugin_api_version(void)   returns GCS_PLUGIN_API_VERSION
 *     int      gcs_plugin_load(const GcsHost*) registers buttons and handlers
 *                                              and returns 0, or non-zero to
 *                                              be dropped
 *
 * gcs_plugin_load() runs once, on the UI thread, after settings, links and
 * video are up and before the first frame, so it may also open a device or
 * start a worker. Nothing is ever unloaded. */

#if defined(__cplusplus) && !defined(GCS_PLUGIN_HOST)

/* ═════════════════════════════════════════════════════════════════════════════
 * C++ convenience. Everything from here down is compiled into the plugin.
 *
 *   GCS_PLUGIN(ident, tag, label, tooltip) { ... }   a button; body sees `ctx`
 *   GCS_PLUGIN_INIT(ident) { ... }                    its startup hook; sees `init`
 *   GCS_ON_VIDEO_CLICK(ident) { ... }                 sees `ctx` and `click`
 *   GCS_ON_VIDEO_BOX(ident) { ... }                   sees `ctx` and `box`
 *
 * Buttons appear in the order they are written in a file. An exception that
 * escapes one is caught and logged: it costs a button press, not the app.
 * ═════════════════════════════════════════════════════════════════════════════ */

#include <cstdarg>
#include <cstdio>
#include <exception>

namespace gcs_detail {
inline const GcsHost*& host()
{
    static const GcsHost* h = nullptr;
    return h;
}
} // namespace gcs_detail

// A printf-style line in the app's event log. Any thread.
#ifdef __GNUC__
inline void gcs_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
#endif
inline void gcs_log(const char* fmt, ...)
{
    char text[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    if (const GcsHost* h = gcs_detail::host()) h->log(text);
}

// ── Sending. Any thread. ──────────────────────────────────────────────────────

// Any MAV_CMD as a COMMAND_LONG.
inline bool gcs_command_long(uint8_t tsys, uint8_t tcomp, uint16_t command,
                             float p1 = 0.f, float p2 = 0.f, float p3 = 0.f, float p4 = 0.f,
                             float p5 = 0.f, float p6 = 0.f, float p7 = 0.f)
{
    const float p[7] = { p1, p2, p3, p4, p5, p6, p7 };
    return gcs_detail::host()->command_long(tsys, tcomp, command, p) != 0;
}

// Any MAVLink message; see GcsHost::send_message. With MAVLink's own headers
// to hand, a packed struct is already the payload:
//
//     mavlink_set_position_target_local_ned_t sp = {};
//     ...
//     gcs_send_message(MAVLINK_MSG_ID_SET_POSITION_TARGET_LOCAL_NED, &sp, sizeof(sp));
inline bool gcs_send_message(uint32_t msgid, const void* payload, size_t len, int crc_extra = -1)
{
    if (len > 255) return false;
    return gcs_detail::host()->send_message(msgid, payload, (uint8_t)len, crc_extra) != 0;
}

// The vehicle as of the last frame, for a worker thread that has no ctx.
inline bool gcs_vehicle(GcsVehicle& out)
{
    out.size = sizeof(GcsVehicle);
    return gcs_detail::host()->vehicle(&out) != 0;
}

// What ctx.sender points at: the two calls above under the names plugins have
// always used.
struct GcsSender {
    void command_long(uint8_t tsys, uint8_t tcomp, uint16_t command,
                      float p1 = 0.f, float p2 = 0.f, float p3 = 0.f, float p4 = 0.f,
                      float p5 = 0.f, float p6 = 0.f, float p7 = 0.f) const
    { gcs_command_long(tsys, tcomp, command, p1, p2, p3, p4, p5, p6, p7); }

    bool send_message(uint32_t msgid, const void* payload, size_t len, int crc_extra = -1) const
    { return gcs_send_message(msgid, payload, len, crc_extra); }
};

// ── What a button is handed ───────────────────────────────────────────────────

struct PluginCamera {
    bool        streaming;
    const char* url;
    int         frame_w, frame_h;
};

// Valid only for the duration of the call — copy anything you intend to keep.
struct PluginContext {
    const GcsVehicle* vehicle;     // never null; this frame's telemetry
    const GcsSender*  sender;      // never null; sends to this vehicle
    bool              connected;   // a heartbeat has been seen; tsys/tcomp are real
    uint8_t           tsys;        // target system id (1 when not connected)
    uint8_t           tcomp;       // target component id
    PluginCamera      camera;
    int               slot;        // which button is running; -1 for a video event
};

// Handed to a startup hook.
struct PluginInit {
    int slot;   // the button this hook belongs to
};

using VideoPoint = GcsVideoPoint;
using VideoClick = GcsVideoClick;
struct VideoBox : GcsVideoBox {    // min is the top-left corner whichever way it was dragged
    int   px_w() const { return max.x - min.x; }
    int   px_h() const { return max.y - min.y; }
    float u_w()  const { return max.u - min.u; }
    float v_h()  const { return max.v - min.v; }
};

using PluginFn           = void (*)(const PluginContext& ctx);
using PluginInitFn       = void (*)(const PluginInit& init);
using PluginVideoClickFn = void (*)(const PluginContext& ctx, const VideoClick& click);
using PluginVideoBoxFn   = void (*)(const PluginContext& ctx, const VideoBox& box);

// ── Camera. UI thread. ────────────────────────────────────────────────────────

inline void gcs_camera_start(const char* url)     { gcs_detail::host()->camera_start(url); }
inline void gcs_camera_stop()                     { gcs_detail::host()->camera_stop(); }
inline bool gcs_camera_snapshot(const char* path) { return gcs_detail::host()->camera_snapshot(path) != 0; }

// ── A button's face. UI thread. ───────────────────────────────────────────────
//
// The macro's tag and label are what a button starts up as. These change it
// afterwards, so it can carry state: "REC" flipping to "STOP", a preset number.
// Nothing is saved to disk; GCS_PLUGIN_INIT is where an opening state goes.
// The _at forms address any button by its slot.

inline void gcs_plugin_set_tag_at(int slot, const char* tag)         { gcs_detail::host()->set_tag(slot, tag); }
inline void gcs_plugin_set_label_at(int slot, const char* label)     { gcs_detail::host()->set_label(slot, label); }
inline void gcs_plugin_set_tooltip_at(int slot, const char* tooltip) { gcs_detail::host()->set_tooltip(slot, tooltip); }
inline void gcs_plugin_set_engaged_at(int slot, bool engaged)        { gcs_detail::host()->set_engaged(slot, engaged); }
inline bool gcs_plugin_engaged_at(int slot)                          { return gcs_detail::host()->engaged(slot) != 0; }

inline void gcs_plugin_set_tag(const PluginContext& ctx, const char* tag)         { gcs_plugin_set_tag_at(ctx.slot, tag); }
inline void gcs_plugin_set_label(const PluginContext& ctx, const char* label)     { gcs_plugin_set_label_at(ctx.slot, label); }
inline void gcs_plugin_set_tooltip(const PluginContext& ctx, const char* tooltip) { gcs_plugin_set_tooltip_at(ctx.slot, tooltip); }
inline void gcs_plugin_set_engaged(const PluginContext& ctx, bool engaged)        { gcs_plugin_set_engaged_at(ctx.slot, engaged); }
inline void gcs_plugin_set_tag(const PluginInit& init, const char* tag)           { gcs_plugin_set_tag_at(init.slot, tag); }
inline void gcs_plugin_set_label(const PluginInit& init, const char* label)       { gcs_plugin_set_label_at(init.slot, label); }
inline void gcs_plugin_set_tooltip(const PluginInit& init, const char* tooltip)   { gcs_plugin_set_tooltip_at(init.slot, tooltip); }
inline void gcs_plugin_set_engaged(const PluginInit& init, bool engaged)          { gcs_plugin_set_engaged_at(init.slot, engaged); }

// ── Registration ──────────────────────────────────────────────────────────────
//
// Each macro leaves a static object that adds itself to a list when the library
// is loaded; gcs_plugin_load() at the bottom walks the lists and hands them to
// the app. The lists are function-local statics because the objects are built
// in an order the standard leaves open across files, and inline so that every
// file of a plugin shares the one.

namespace gcs_detail {

template <class T>
struct List {
    T* head = nullptr;
    T* tail = nullptr;
    void add(T* n)
    {
        if (tail) tail->next = n; else head = n;
        tail = n;
    }
};
template <class T>
inline List<T>& list()
{
    static List<T> l;
    return l;
}

struct Button {
    const char *tag, *label, *tooltip;
    PluginFn    fn;
    int         slot = -1;
    Button*     next = nullptr;
    Button(const char* t, const char* l, const char* tip, PluginFn f)
        : tag(t), label(l), tooltip(tip), fn(f) { list<Button>().add(this); }
};
struct Init {
    PluginFn     owner;
    PluginInitFn fn;
    Init*        next = nullptr;
    Init(PluginFn o, PluginInitFn f) : owner(o), fn(f) { list<Init>().add(this); }
};
struct Click {
    const char*        name;
    PluginVideoClickFn fn;
    Click*             next = nullptr;
    Click(const char* n, PluginVideoClickFn f) : name(n), fn(f) { list<Click>().add(this); }
};
struct Box {
    const char*      name;
    PluginVideoBoxFn fn;
    Box*             next = nullptr;
    Box(const char* n, PluginVideoBoxFn f) : name(n), fn(f) { list<Box>().add(this); }
};

inline PluginContext context(const GcsContext* c)
{
    static const GcsSender sender;
    return PluginContext{ c->vehicle, &sender, c->connected != 0, c->tsys, c->tcomp,
                          PluginCamera{ c->camera->streaming != 0, c->camera->url,
                                        c->camera->frame_w, c->camera->frame_h },
                          c->slot };
}

// The app calls these, and they call the plugin's own function. Nothing thrown
// gets past them: an exception has no business crossing into another binary.
template <class Call>
inline void guarded(const char* what, const char* name, Call call)
{
    try {
        call();
    } catch (const std::exception& e) {
        gcs_log("%s %s threw: %s", what, name, e.what());
    } catch (...) {
        gcs_log("%s %s threw", what, name);
    }
}
inline void run_button(const GcsContext* c, void* user)
{
    const Button* b = static_cast<const Button*>(user);
    guarded("plugin", b->label, [&] { b->fn(context(c)); });
}
inline void run_click(const GcsContext* c, const GcsVideoClick* click, void* user)
{
    const Click* h = static_cast<const Click*>(user);
    guarded("video click handler", h->name, [&] { h->fn(context(c), *click); });
}
inline void run_box(const GcsContext* c, const GcsVideoBox* box, void* user)
{
    const Box* h = static_cast<const Box*>(user);
    VideoBox b;
    static_cast<GcsVideoBox&>(b) = *box;
    guarded("video box handler", h->name, [&] { h->fn(context(c), b); });
}

} // namespace gcs_detail

#define GCS_PLUGIN(ident, tag, label, tooltip)                                 \
    static void ident(const PluginContext& ctx);                               \
    static gcs_detail::Button ident##_gcs_button((tag), (label), (tooltip),    \
                                                 &ident);                      \
    static void ident([[maybe_unused]] const PluginContext& ctx)

// Runs once when the plugin is loaded, before the first frame: where a caption
// that reflects state gets its opening value, and where a device may be opened
// or a worker started. Names the GCS_PLUGIN it belongs to, in the same file,
// and may sit above or below it.
#define GCS_PLUGIN_INIT(ident)                                                 \
    static void ident(const PluginContext& ctx);                               \
    static void ident##_gcs_init(const PluginInit& init);                      \
    static gcs_detail::Init ident##_gcs_init_hook(&ident, &ident##_gcs_init);  \
    static void ident##_gcs_init([[maybe_unused]] const PluginInit& init)

#define GCS_ON_VIDEO_CLICK(ident)                                              \
    static void ident(const PluginContext& ctx, const VideoClick& click);      \
    static gcs_detail::Click ident##_gcs_vclick(#ident, &ident);               \
    static void ident([[maybe_unused]] const PluginContext& ctx,                  \
                      [[maybe_unused]] const VideoClick& click)

#define GCS_ON_VIDEO_BOX(ident)                                                \
    static void ident(const PluginContext& ctx, const VideoBox& box);          \
    static gcs_detail::Box ident##_gcs_vbox(#ident, &ident);                   \
    static void ident([[maybe_unused]] const PluginContext& ctx,                  \
                      [[maybe_unused]] const VideoBox& box)

// ── The two exports ───────────────────────────────────────────────────────────
//
// Inline, so a plugin of several files has one of each, and marked to be kept
// and exported although nothing in the plugin calls them.

extern "C" GCS_PLUGIN_EXPORT inline uint32_t gcs_plugin_api_version(void)
{
    return GCS_PLUGIN_API_VERSION;
}

extern "C" GCS_PLUGIN_EXPORT inline int gcs_plugin_load(const GcsHost* host)
{
    using namespace gcs_detail;
    gcs_detail::host() = host;

    for (Button* b = list<Button>().head; b; b = b->next)
        b->slot = host->add_button(b->tag, b->label, b->tooltip, &run_button, b);
    for (Click* h = list<Click>().head; h; h = h->next)
        host->on_video_click(h->name, &run_click, h);
    for (Box* h = list<Box>().head; h; h = h->next)
        host->on_video_box(h->name, &run_box, h);

    // Startup hooks, top to bottom down the rail.
    for (Button* b = list<Button>().head; b; b = b->next)
        for (Init* i = list<Init>().head; i; i = i->next)
            if (i->owner == b->fn)
                guarded("plugin init hook for", b->label, [&] { i->fn(PluginInit{ b->slot }); });
    return 0;
}

#endif /* __cplusplus && !GCS_PLUGIN_HOST */

#endif /* FBP_PLUGIN_H */
