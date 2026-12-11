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

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

#include "frontend/source/video_options.hpp"

#include <gst/gst.h>
#include <gst/app/gstappsink.h>

// Waiting: the feed failed or stalled while still wanted, and will be tried
// again at retry_at_us. Error: it failed and nobody wants it back.
enum class VideoState { Idle, Connecting, Playing, Waiting, Error };

// ── VideoPlayer ───────────────────────────────────────────────────────────────
//
// Owns a GStreamer pipeline and exposes the latest decoded frame as raw RGB
// bytes. Thread-safety contract:
//   • pipeline / appsink  — UI thread only (start / stop / poll)
//   • state               — atomic; readable from any thread
//   • frame_data/w/h/new  — guarded by frame_mtx
//   • url / error_msg     — UI thread only
//   • want / retry        — UI thread only
//
// While `want` is set the player keeps the feed up on its own: an error, an end
// of stream or a picture that stops arriving tears the pipeline down and builds
// it again after a pause that grows with each failure in a row (1, 2, 4, 8, then
// every 10 s). Only video_player_stop() clears it.
struct VideoPlayer {
    std::atomic<VideoState> state { VideoState::Idle };
    char url[512]       = {};
    char error_msg[256] = {};
    VideoOptions opts;   // UI thread; read by the pipeline only while it is built

    bool    want        = false;
    int     failures    = 0;   // in a row; a frame resets it
    int64_t retry_at_us = 0;   // g_get_monotonic_time(), while Waiting
    int64_t started_us  = 0;   // when the pipeline was last built
    std::atomic<int64_t> last_frame_us { 0 };

    GstElement* pipeline = nullptr;
    GstElement* appsink  = nullptr;

    std::mutex           frame_mtx;
    std::vector<uint8_t> frame_data;   // latest RGB frame
    int  frame_w   = 0;
    int  frame_h   = 0;
    bool new_frame = false;
};

// Call once at startup before any VideoPlayer is used.
void video_player_init();

// Build the GStreamer pipeline from vp.url, transition to Connecting, and keep
// it up from then on (see `want`).
// Supported URL schemes:  rtsp://...   udp://host:port
// The URL is handed to the source element as a property, never written into
// the pipeline description, so nothing in it can add elements to the pipeline.
void video_player_start(VideoPlayer& vp);

// Stop the pipeline, stop reconnecting, and reset to Idle. UI thread.
void video_player_stop(VideoPlayer& vp);

// Poll the GStreamer bus for error / EOS events, watch for a stalled picture,
// and rebuild the pipeline when a retry is due. Call once per frame.
void video_player_poll(VideoPlayer& vp);

// Seconds until the next attempt while Waiting, else 0.
int video_player_retry_in_s(const VideoPlayer& vp);

// Call once on application exit.
void video_player_shutdown();
