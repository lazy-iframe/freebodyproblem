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


// frontend/source/plugin_host.hpp
//
// The app's side of plugins/fbp_plugin.h: loading the shared libraries in the
// plugins folder, the buttons and video handlers they register, and the table
// of functions they call back through. Nothing of a plugin's is compiled into
// the app; what crosses between the two is that header's C structs and nothing
// else.

#pragma once

#include <memory>
#include <string>
#include <vector>

#define GCS_PLUGIN_HOST   // the header's C half only: its C++ half is the plugin's
#include "plugins/fbp_plugin.h"

#include "backend/vehicle/state.hpp"

class MavlinkSender;
class Vehicle;

// One button on the rail.
struct PluginSlot {
    std::string tag;       // 1–3 characters, drawn inside the square button
    std::string label;     // caption under the button
    std::string tooltip;   // hover text; empty for none
    bool        engaged;   // draw the plate in the ARMED red
    GcsButtonFn fn;
    void*       user;
};

// Who a plugin is being run for. Built by center_view_plugin_context(), which
// is what knows the camera.
struct PluginContext {
    const VehicleState* vehicle;   // never null
    MavlinkSender*      sender;    // never null; where what the plugin sends goes
    GcsCamera           camera;
};

// Loads every library in `user_dir`, in file-name order. A folder that does not
// exist yet is made first and given what is in `bundled_dir` — the example
// plugin the app ships with, its source and the header — so a fresh install
// has buttons and a template, and deleting them later sticks. Called once,
// before the first frame.
void plugin_host_load(const std::string& user_dir, const std::string& bundled_dir);

// The vehicle on screen, once a frame: what a plugin's worker thread sends to
// and reads when it is not inside a call. `vehicle` may be null.
void plugin_host_set_active(const std::shared_ptr<Vehicle>& vehicle, const VehicleState& vs);

// The buttons, in slot order.
const std::vector<PluginSlot>& gcs_plugins();

// UI thread. False when there is no such slot.
bool plugin_run_button(int slot, const PluginContext& ctx);
void plugin_video_click(const PluginContext& ctx, const GcsVideoClick& click);
void plugin_video_box(const PluginContext& ctx, const GcsVideoBox& box);
// Whether anybody is listening. The feed only swallows clicks, and only draws
// the selection rubber band, when something is there to receive them.
bool plugin_has_video_click();
bool plugin_has_video_box();

// The camera half of the table; implemented by the centre view, which owns the
// pipeline. UI thread.
void gcs_camera_start(const char* url);
void gcs_camera_stop();
bool gcs_camera_snapshot(const char* path);
