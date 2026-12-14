---
title: Plugins
description: Your own code on the button rail, built separately and loaded at startup.
---

Every square button on the rail down the right of the centre column is a
function in a plugin: a shared library the app loads when it starts. Nothing of
a plugin is compiled into the app, and a plugin needs nothing of the app's but
one header, [`fbp_plugin.h`](https://github.com/lazy-iframe/freebodyproblem/blob/development/plugins/fbp_plugin.h).

```cpp
#include "fbp_plugin.h"

GCS_PLUGIN(shutter, "SHT", "SHUTTER", "Trigger the camera shutter once")
{
    if (!ctx.connected) { gcs_log("shutter: no link"); return; }
    ctx.sender->command_long(ctx.tsys, ctx.tcomp, 203,   // DO_DIGICAM_CONTROL
                             0, 0, 0, 0, 1, 0, 0);
    gcs_log("shutter fired");
}
```

Build it and put it in the plugins folder; the button is there the next time the
app starts.

| Platform | Build | Plugins folder |
| --- | --- | --- |
| Linux | `g++ -std=c++17 -shared -fPIC shutter.cpp -o shutter.so` | `~/.config/freebodyproblem/plugins` (or under `$XDG_CONFIG_HOME`) |
| macOS | `clang++ -std=c++17 -shared -fPIC shutter.cpp -o shutter.dylib` | `~/.config/freebodyproblem/plugins` |
| Windows | `cl /std:c++17 /LD /EHsc shutter.cpp` | `%APPDATA%\freebodyproblem\plugins` |

That folder sits beside `settings.json`. The first time the app runs it creates
it and puts the example plugin there — `examples.so`, its source
`example_plugins.cpp`, this file and `fbp_plugin.h` — so there are buttons to
press and a template to copy. They are yours from then on: delete `examples.so`
and its ten buttons are gone, and they do not come back.

`GCS_PLUGIN(ident, tag, label, tooltip)` takes a unique C++ identifier, the 1–3
characters drawn inside the square, the caption under it, and the hover text
(`nullptr` for none). The body is an ordinary function with one implicit
argument, `ctx`. The tag and label are what the button starts up as; both can be
changed later — see [Naming the button](#naming-the-button).

A plugin is ordinary native code. It can link whatever it likes — a ROS client
library, a vendor SDK, a tracker — start threads, open devices, and do any
amount of work behind a button.

## Loading

- Every `.so` (`.dylib`, `.dll`) in the folder is loaded, in file-name order,
  and buttons run down the rail in that order: within a file, the order they
  are written. Prefix file names (`10_camera.so`, `20_gimbal.so`) to arrange them.
- The event log says what happened to each one: `plugin shutter.so loaded: 1
  button(s)`, or why it was not.
- A plugin built against a different `GCS_PLUGIN_API_VERSION` is refused, not
  loaded. The number only changes when an old plugin could not survive; rebuild
  against the app's current header. New fields are added to the end of the
  structs without it changing.
- Plugins load once, at startup, and are never unloaded. Restart the app to
  pick up a rebuilt one.
- Set `FBP_PLUGIN_DIR` to load from another folder instead — a plugin's own
  build folder while working on it: `FBP_PLUGIN_DIR=build/plugins ./build/freebodyproblem`.
- **A plugin runs inside the app, with the app's rights.** Anything in that
  folder is code you are choosing to run, and a crash in it is a crash of the
  ground station.

## What `ctx` gives you

| Field | What it holds |
| --- | --- |
| `ctx.vehicle` | `const GcsVehicle*` — this frame's telemetry, what the topbar and HUD show: `mode`, `armed`, `lat`/`lon`, `alt_rel`, `alt_asl`, `roll`/`pitch`/`yaw`, `heading`, `airspeed`, `groundspeed`, `climb`, `throttle`, GPS fix and satellites, `voltage_V`, `current_A`, `battery_remaining`, `time_since_boot_s`. Units are in `fbp_plugin.h` |
| `ctx.sender` | sends to this vehicle: `command_long` and `send_message` |
| `ctx.connected` | a heartbeat has been seen; `tsys`/`tcomp` are real |
| `ctx.tsys`, `ctx.tcomp` | target system / component id |
| `ctx.camera` | `streaming`, `url`, `frame_w`, `frame_h` for the live feed |
| `ctx.slot` | this button's position on the rail; used by the rename and engaged calls |

`ctx` is valid only for the duration of the call — copy anything you keep.

## Sending to the vehicle

Any `MAV_CMD`, as a `COMMAND_LONG`:

```cpp
ctx.sender->command_long(ctx.tsys, ctx.tcomp, cmd, p1, p2, p3, p4, p5, p6, p7);
```

And any MAVLink message at all, from its id and its payload as it goes on the
wire. The app adds the header, sequence number, checksum and signature, and the
frame is in the telemetry log like any other:

```cpp
// With MAVLink's generated headers in your plugin, the packed struct is the payload.
mavlink_set_position_target_local_ned_t sp = {};
sp.target_system = ctx.tsys;  sp.target_component = ctx.tcomp;
sp.coordinate_frame = MAV_FRAME_LOCAL_NED;  sp.type_mask = 0x0DF8;  sp.x = 10;
ctx.sender->send_message(MAVLINK_MSG_ID_SET_POSITION_TARGET_LOCAL_NED, &sp, sizeof(sp));
```

Without them, pack the bytes yourself: little-endian, fields in MAVLink's wire
order (largest type first, not the order the XML lists them). A message the
app's dialect, `ardupilotmega`, does not define needs its CRC seed as a fourth
argument; without it `send_message` returns `false`.

From a thread of the plugin's own there is no `ctx`. `gcs_command_long(...)` and
`gcs_send_message(...)` are the same calls as free functions and go to the
vehicle on screen, and `gcs_vehicle(v)` fills a `GcsVehicle` with its state as
of the last frame. Those three and `gcs_log` are the only calls safe off the UI
thread.

What a plugin cannot do yet is *receive*: there is no hook for incoming
messages beyond the fields in `GcsVehicle`.

## Without the macros

The macros are C++ convenience and compile into the plugin. Underneath is a C
interface, and a plugin in C — or anything that can export two C functions —
uses it directly:

```c
#include "fbp_plugin.h"

static const GcsHost* host;

static void press(const GcsContext* ctx, void* user)
{
    const float p[7] = { 0, 0, 0, 0, 1, 0, 0 };
    host->command_long(ctx->tsys, ctx->tcomp, 203, p);
    host->log("shutter fired");
}

GCS_PLUGIN_EXPORT uint32_t gcs_plugin_api_version(void) { return GCS_PLUGIN_API_VERSION; }
GCS_PLUGIN_EXPORT int gcs_plugin_load(const GcsHost* h)
{
    host = h;
    h->add_button("SHT", "SHUTTER", "Trigger the camera shutter once", press, NULL);
    return 0;
}
```

`GcsHost` in `fbp_plugin.h` is the whole of what the app does for a plugin.

## Naming the button

The macro's `label` is the caption under the square and `tag` is what is drawn
inside it. Neither is fixed at registration — a plugin can rename its own button
so it shows what it will do next rather than what it is called:

```cpp
GCS_PLUGIN(record, "REC", "RECORD", "Start / stop recording")
{
    static bool rolling = false;
    rolling = !rolling;
    gcs_plugin_set_label(ctx, rolling ? "RECORDING" : "RECORD");
    gcs_plugin_set_tag  (ctx, rolling ? "STOP"      : "REC");
}
```

`gcs_plugin_set_label`, `gcs_plugin_set_tag` and `gcs_plugin_set_tooltip` act on
the button being pressed. The `*_at(slot, …)` forms address any button by its
position on the rail (0-based, registration order) — one plugin can relabel
another. Changes last until something changes them again; nothing is saved to
disk, so the macro's names are what you get on the next start.

Captions are clipped to the rail width — roughly 11 characters — and the tooltip
carries the full text. A tag longer than about three characters overflows its
plate.

### Setting the opening name

The macro's `tag` and `label` are literals, so they can only tell the truth
about state known at compile time. A button whose caption reflects something
decided at startup needs `GCS_PLUGIN_INIT`, which runs once before the first
frame:

```cpp
static bool s_power_on = false;

GCS_PLUGIN(payload, "OFF", "PAYLOAD POWER", "Toggle payload power")
{
    s_power_on = !s_power_on;
    gcs_plugin_set_tag(ctx, s_power_on ? "ON" : "OFF");
}

GCS_PLUGIN_INIT(payload)
{
    gcs_plugin_set_tag(init, s_power_on ? "ON" : "OFF");
}
```

The hook names the plugin it belongs to and may sit above or below it. Hooks run
in rail order, on the UI thread, after the link and video stack are up and
before any frame is drawn — so a hook can also open a device or start a worker,
not only rename its button. There is no matching shutdown hook.

## Showing that a plugin is live

A button rests as the app's usual dark well, its seam and caption picking up the
rail's blue instead of amber. Pressing one flashes the plate red for ~350 ms so
a momentary plugin visibly fires, and a plugin that is *doing* something can
hold that red for as long as it runs:

```cpp
GCS_PLUGIN(record, "REC", "RECORD", "Start / stop recording")
{
    static bool rolling = false;
    rolling = !rolling;
    gcs_plugin_set_engaged(ctx, rolling);
}
```

It is the same red as the ARMED annunciator, deliberately — on this UI red means
something is live right now. Nothing infers the state: the button is engaged
only while a plugin says so, so set it back to `false` when the work stops.
`gcs_plugin_set_engaged_at(slot, …)` and `gcs_plugin_engaged_at(slot)` reach
other buttons, and the `PluginInit` overload sets the opening state.

## Video events

Not every plugin is a button. A click on the video feed, or a click dragged into
a box, runs handlers you write the same way:

```cpp
GCS_ON_VIDEO_CLICK(track_point)
{
    if (!ctx.connected) return;
    // MAV_CMD_CAMERA_TRACK_POINT wants normalised coordinates
    ctx.sender->command_long(ctx.tsys, ctx.tcomp, 2004,
                             click.at.u, click.at.v, 0.05f, 0, 0, 0, 0);
}

GCS_ON_VIDEO_BOX(track_rectangle)
{
    if (!ctx.connected) return;
    // MAV_CMD_CAMERA_TRACK_RECTANGLE wants two corners, already sorted for you
    ctx.sender->command_long(ctx.tsys, ctx.tcomp, 2005,
                             box.min.u, box.min.v, box.max.u, box.max.v, 0, 0, 0);
}
```

Both get the usual `ctx` plus the gesture:

| | |
| --- | --- |
| `click.at` | `u`, `v` (0..1 across the frame, from the top-left) and `x`, `y` (decoded-frame pixels) |
| `box.min`, `box.max` | the same two forms for each corner, sorted so `min` is the top-left whichever way the drag went |
| `frame_w`, `frame_h` | the decoded frame size those pixels refer to |
| `box.px_w()`, `px_h()`, `u_w()`, `v_h()` | box size in pixels and in normalised units |

- **Coordinates are in the frame, never the window.** The letterbox bars around
  the picture are already accounted for, so a handler's numbers mean the same
  thing at any window size, and clicks on the bars do not fire at all.
- **Click or box is decided by drag distance** — under ~5 px is a click. A firm
  click never turns into a one-pixel selection.
- **Only while the feed is playing**, and `ctx.slot` is `-1`: a video event has
  no button, so the rename and engaged calls have nothing to act on. Pair the
  gesture with a rail button (as `STOP TRACK` does) if you need one.
- **Handlers stack.** Every registered handler runs for the same gesture, in
  registration order — the first to answer does not consume it. One throwing is
  logged by name and the others still run.
- The rubber band drawn during a drag only appears if some `GCS_ON_VIDEO_BOX`
  handler exists; with nobody listening the feed ignores clicks entirely.

## Camera helpers

```cpp
void gcs_camera_start(const char* url);      // rtsp://… or udp://host:port
void gcs_camera_stop();
bool gcs_camera_snapshot(const char* path);  // current frame → PNG; a relative path lands in <save folder>/snapshots
```

## Rules

- **Plugins run on the UI thread**, inside the frame where the button was
  clicked. That is what makes `ctx` safe to read without locking and the sender
  calls safe to issue — but anything that blocks freezes the GCS. Long work
  belongs on a thread your plugin starts and owns; don't touch `ctx` from it,
  and call only what [Sending to the vehicle](#sending-to-the-vehicle) lists.
- **Exceptions** escaping a plugin are caught and logged, not fatal. A crash is
  not an exception: a null pointer in a plugin takes the app with it.
- **`gcs_log(fmt, …)`** writes to the bottom-bar log and is `printf`-checked.
