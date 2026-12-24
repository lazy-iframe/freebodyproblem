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


#include <filesystem>
#include "frontend/source/cache_dir.hpp"
#include "frontend/elements/center_view.hpp"
#include "frontend/source/layout.hpp"
#include "frontend/components/others/ui_kit.hpp"
#include "frontend/components/map/map_view.hpp"
#include "frontend/components/map/map_view_3d.hpp"
#include "frontend/source/vehicle_ui_state.hpp"
#include "frontend/components/others/plugin_rail.hpp"
#include "frontend/elements/swarm_view.hpp"
#include "frontend/source/video_player.hpp"
#include "frontend/source/app_log.hpp"
#include "backend/mavlink/sender/sender.hpp"
#include "backend/vehicle/firmware_profile.hpp"
#include "frontend/source/plugin_host.hpp"   // gcs_camera_* are implemented here
#include "frontend/source/settings.hpp"
#include "imgui.h"
#include "stb_image_write.h"

#include <GLFW/glfw3.h>   // brings in OpenGL3 core header
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

// The Windows SDK ships the OpenGL 1.1 headers; GL_CLAMP_TO_EDGE is 1.2.
// The runtime supports it fine — only the declaration is missing.
// (Same workaround as map_view.cpp.)
#ifndef GL_CLAMP_TO_EDGE
#  define GL_CLAMP_TO_EDGE 0x812F
#endif

// ── Module-level state ────────────────────────────────────────────────────────

static VideoPlayer s_vp;
static GLuint      s_tex_id   = 0;
static int         s_tex_w    = 0;
static int         s_tex_h    = 0;

// Config form persistent state
static char s_url_buf[512] = "rtsp://";
static int  s_proto_sel    = 0;   // 0 = RTSP, 1 = UDP

// Where the feed's URL and whether it is wanted are kept across sessions; null
// until center_view_video_init().
static AppSettings* s_settings = nullptr;

// The decoder settings in force; see their form below.
static VideoOptions video_options();

// Centre view display mode
enum class CenterMode { MapAndVideo, VideoOnly, MapOnly, Swarm };
static CenterMode s_mode = CenterMode::MapAndVideo;

// What SWARM was pressed from, so a second press of SWARM goes back to it.
static CenterMode s_pre_swarm_mode = CenterMode::MapAndVideo;

// Fullscreen feed: the second press of VIDEO, when VIDEO is already the mode.
// Only the topbar and this view's own header survive it — the sidebars are the
// operator's own choice to hide, so nothing about the vehicle is being kept
// from them that they did not just ask to hide.
static bool s_video_full = false;

// Fullscreen map: the second press of MAP, when MAP is already the mode.
// Unlike the feed's, this one keeps the left sidebar — the tabs are how a
// mission is planned, and the map is what a mission is planned on, so the two
// are wanted at once. What it drops is the right sidebar and the plugin rail,
// whose content comes back as the overlay in the map's top-right corner.
static bool s_map_full = false;

// The feed beside the map in SWARM: the toggle at the map's top-right corner.
// Kept while the fleet grows past the point the feed fits, so it comes back
// when the card column narrows again.
static bool s_swarm_video = false;

// The map's rectangle as it was last drawn. The overlay is submitted after the
// centre view, by the render loop, and needs to know where the map ended up;
// this is the one place that computes it.
static float s_span_x = 0.0f, s_span_w = 0.0f;   // see center_view_span()
static float s_map_x = 0.0f, s_map_y = 0.0f, s_map_w = 0.0f, s_map_h = 0.0f;


// The mode on screen, which a narrow screen can overrule: it has no room for
// MAP + VIDEO and shows the map in its place — fullscreen, which keeps the left
// sidebar, so it is the choice that gives up least. s_mode is left alone, so
// the screen it was picked on comes back when the window widens again.
static CenterMode shown_mode(const GcsLayout& l)
{
    return (l.narrow && s_mode == CenterMode::MapAndVideo) ? CenterMode::MapOnly
                                                           : s_mode;
}

// ── Helpers ───────────────────────────────────────────────────────────────────

static void delete_texture()
{
    if (s_tex_id) {
        glDeleteTextures(1, &s_tex_id);
        s_tex_id = 0;
        s_tex_w  = 0;
        s_tex_h  = 0;
    }
}

// Upload the latest frame to the GL texture (called on UI / OpenGL thread).
static void upload_frame()
{
    std::lock_guard<std::mutex> lk(s_vp.frame_mtx);
    if (!s_vp.new_frame || s_vp.frame_w <= 0 || s_vp.frame_h <= 0)
        return;

    const int w = s_vp.frame_w;
    const int h = s_vp.frame_h;

    if (!s_tex_id || w != s_tex_w || h != s_tex_h) {
        delete_texture();
        glGenTextures(1, &s_tex_id);
        glBindTexture(GL_TEXTURE_2D, s_tex_id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        s_tex_w = w;
        s_tex_h = h;
    } else {
        glBindTexture(GL_TEXTURE_2D, s_tex_id);
    }

    // The frame's rows are packed tight, w*3 bytes each (video_player.cpp), and
    // GL's default assumes rows padded to 4: say otherwise for this upload.
    GLint align = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0,
                 GL_RGB, GL_UNSIGNED_BYTE, s_vp.frame_data.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, align);
    glBindTexture(GL_TEXTURE_2D, 0);
    s_vp.new_frame = false;
}

// ── Starting and stopping the feed ────────────────────────────────────────────
//
// Every start and stop that someone asked for — the form, the stop button, a
// plugin — goes through these, so the settings always hold the feed as it was
// last left: its URL, and whether it was on. The player's own retries do not.

static void remember_feed(bool on)
{
    if (!s_settings) return;
    if (s_settings->video_url == s_vp.url && s_settings->video_connect == on) return;
    s_settings->video_url     = s_vp.url;
    s_settings->video_connect = on;
    settings_save(*s_settings);
}

static void start_feed(const char* url)
{
    if (s_vp.state.load(std::memory_order_acquire) != VideoState::Idle) {
        video_player_stop(s_vp);
        delete_texture();
    }
    std::strncpy(s_vp.url, url, sizeof(s_vp.url) - 1);
    s_vp.url[sizeof(s_vp.url) - 1] = '\0';
    s_vp.opts = video_options();
    video_player_start(s_vp);
    // A URL the player refused at once is not one to connect to next time.
    remember_feed(s_vp.want);
}

static void stop_feed()
{
    video_player_stop(s_vp);
    delete_texture();
    remember_feed(false);
}

void center_view_video_init(AppSettings* settings)
{
    s_settings = settings;
    if (!settings || settings->video_url.empty()) return;
    std::snprintf(s_url_buf, sizeof(s_url_buf), "%s", settings->video_url.c_str());
    s_proto_sel = std::strncmp(s_url_buf, "udp://", 6) == 0 ? 1 : 0;
    std::snprintf(s_vp.url, sizeof(s_vp.url), "%s", s_url_buf);
    if (settings->video_connect) {
        s_vp.opts = video_options();
        gcs_log("video: connecting to %s, as when last closed", s_vp.url);
        video_player_start(s_vp);
    }
}

// ── Decoder settings form ─────────────────────────────────────────────────────
//
// To the right of the URL form, folded away until asked for. Kept in settings, and applied
// when the feed is next connected: the form is only on screen while it is not.

static VideoOptions s_local_opts;   // before center_view_video_init, or without settings

static VideoOptions video_options()
{
    return s_settings ? s_settings->video_options : s_local_opts;
}

static void set_video_options(const VideoOptions& o)
{
    if (o == video_options()) return;
    if (!s_settings) { s_local_opts = o; return; }
    s_settings->video_options = o;
    settings_save(*s_settings);
}

static void option_tip(const char* text)
{
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

static void draw_video_options(float form_w)
{
    VideoOptions o = video_options();

    // Only a UDP feed has to be told. The buttons are dead for RTSP, not gone,
    // so that the form does not jump about as the URL is typed.
    const bool udp = std::strncmp(s_url_buf, "udp://", 6) == 0;
    ImGui::TextDisabled("%s", udp ? "UDP PAYLOAD" : "UDP PAYLOAD  \xc2\xb7  NOT FOR RTSP");
    ImGui::BeginDisabled(!udp);
    {
        struct Payload { const char* label; VideoPayload v; const char* tip; };
        static const Payload PAYLOADS[] = {
            { "AUTO##vpay",      VideoPayload::Auto,
              "Work out the payload and codec from the packets themselves. The steps are logged." },
            { "RTP##vpay",       VideoPayload::Rtp,
              "H.264 or H.265 straight in RTP: GStreamer's rtph264pay or rtph265pay, and most "
              "companion computers." },
            { "MPEG-TS##vpay",   VideoPayload::MpegTs,
              "An MPEG transport stream straight in UDP: FFmpeg's -f mpegts to a udp:// address, "
              "and many encoders and gimbals." },
            { "MP2TS IN RTP##vpay", VideoPayload::RtpMpegTs,
              "An MPEG transport stream inside RTP: FFmpeg's -f rtp_mpegts, GStreamer's rtpmp2tpay." },
        };
        const float w = (form_w - 4.0f) * 0.5f;
        for (int i = 0; i < 4; ++i) {
            if (i % 2) ImGui::SameLine(0, 4);
            if (ui_grid_button(PAYLOADS[i].label, { w, 22.0f }, udp && o.payload == (int)PAYLOADS[i].v))
                o.payload = (int)PAYLOADS[i].v;
            option_tip(PAYLOADS[i].tip);
        }
    }
    ImGui::EndDisabled();

    // A transport stream says which codec it carries, as RTSP does, and Auto finds out.
    const bool ask_codec = udp && o.payload == (int)VideoPayload::Rtp;
    ImGui::Spacing();
    ImGui::TextDisabled("%s", ask_codec ? "CODEC"
                              : udp && o.payload == (int)VideoPayload::Auto ? "CODEC  \xc2\xb7  DETECTED"
                                                                            : "CODEC  \xc2\xb7  SET BY THE STREAM");
    ImGui::BeginDisabled(!ask_codec);
    {
        const float  w = (form_w - 4.0f) * 0.5f;
        const char*  tip = ask_codec ? "What the camera or companion computer sends. RTP alone does not say, so "
                                       "with the wrong one chosen there is no picture."
                                     : "RTSP and MPEG-TS say which codec they carry, and AUTO finds it out. "
                                       "This is for udp:// feeds with the payload set to RTP.";
        if (ui_grid_button("H.264##vcodec", { w, 22.0f }, ask_codec && o.codec == (int)VideoCodec::H264))
            o.codec = (int)VideoCodec::H264;
        option_tip(tip);
        ImGui::SameLine(0, 4);
        if (ui_grid_button("H.265 (HEVC)##vcodec", { w, 22.0f }, ask_codec && o.codec == (int)VideoCodec::H265))
            o.codec = (int)VideoCodec::H265;
        option_tip(tip);
    }
    ImGui::EndDisabled();

    ImGui::Spacing();
    ImGui::TextDisabled("DECODER");
    {
        // Software, Auto, then each GPU decoder this machine has. A device
        // saved earlier that is not here now (another machine's settings, a
        // driver gone) is shown as such, and Auto's order is what runs.
        const std::vector<VideoDecodeDevice>& devs = video_decode_devices();
        const VideoDecodeDevice* cur = nullptr;
        for (const VideoDecodeDevice& d : devs)
            if (d.id == o.device) cur = &d;
        std::string preview;
        switch ((VideoDecoder)o.decoder) {
        case VideoDecoder::Software: preview = "Software (CPU)"; break;
        case VideoDecoder::Auto:     preview = "Auto (best available)"; break;
        case VideoDecoder::Device:
            preview = cur ? "GPU: " + cur->label : o.device + " (not found \xe2\x80\x94 using Auto)";
            break;
        }
        ImGui::SetNextItemWidth(form_w);
        if (ImGui::BeginCombo("##vdec", preview.c_str())) {
            if (ImGui::Selectable("Software (CPU)", o.decoder == (int)VideoDecoder::Software))
                o.decoder = (int)VideoDecoder::Software;
            option_tip("libav on the CPU. The thread and damaged-frame options below apply to it.");
            if (ImGui::Selectable("Auto (best available)", o.decoder == (int)VideoDecoder::Auto))
                o.decoder = (int)VideoDecoder::Auto;
            option_tip("The best decoder the machine has: a GPU's where there is one, set for the "
                       "least delay, else libav. The options below do not apply to a GPU decoder.");
            for (const VideoDecodeDevice& d : devs) {
                const std::string item = "GPU: " + d.label + "##" + d.id;
                if (ImGui::Selectable(item.c_str(), o.decoder == (int)VideoDecoder::Device && o.device == d.id)) {
                    o.decoder = (int)VideoDecoder::Device;
                    o.device  = d.id;
                }
                option_tip("This GPU's decoder, for H.264 and H.265. Should it not take the "
                           "stream, or fail to start, the next best is used, as in Auto.");
            }
            if (devs.empty())
                ImGui::TextDisabled("No GPU decoders found by GStreamer");
            ImGui::EndCombo();
        }
    }
    const bool sw = o.decoder == (int)VideoDecoder::Software;

    ImGui::BeginDisabled(!sw);
    ImGui::TextDisabled("DECODER THREADS");
    struct Choice { const char* label; VideoDecodeThreads v; const char* tip; };
    static const Choice CHOICES[] = {
        { "1 THREAD##vthr", VideoDecodeThreads::Single,
          "One decoding thread. The least delay; enough for 1080p on most machines." },
        { "SLICE##vthr",    VideoDecodeThreads::Slice,
          "Several threads, each on part of a frame. Adds no delay, but only helps if "
          "the camera's encoder splits its frames into slices." },
        { "FRAME##vthr",    VideoDecodeThreads::Frame,
          "Several threads, each on a whole frame. The most throughput, for 4K or a slow "
          "CPU, but each thread adds a frame of delay." },
    };
    const float bw = (form_w - 8.0f) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        if (i) ImGui::SameLine(0, 4);
        if (ui_grid_button(CHOICES[i].label, { bw, 22.0f }, o.decode_threads == (int)CHOICES[i].v))
            o.decode_threads = (int)CHOICES[i].v;
        option_tip(CHOICES[i].tip);
    }
    ImGui::Checkbox("Show damaged frames##vopt", &o.show_corrupt);
    option_tip("After a lost packet, show the smeared picture the decoder makes of it. "
               "Off, the last good frame is held until the next keyframe instead.");
    ImGui::EndDisabled();

    ImGui::Spacing();
    ImGui::TextDisabled("OUTPUT");
    ImGui::Checkbox("Pace frames to timestamps##vopt", &o.sync);
    option_tip("Show each frame at its timestamp instead of the moment it is decoded. "
               "Steadier motion over a jittery link, at the cost of some delay.");
    ImGui::BeginDisabled(!o.sync);
    ImGui::Checkbox("Drop late frames##vopt", &o.drop_late);
    option_tip("While pacing, skip frames that are already too late to show, and let the "
               "decoder skip ahead, instead of falling further behind. Only with pacing on.");
    ImGui::EndDisabled();

    ImGui::Spacing();
    ImGui::BeginDisabled(o == VideoOptions{});
    if (ui_grid_button("DEFAULTS##vopt", { form_w, 22.0f })) o = VideoOptions{};
    ImGui::EndDisabled();
    ImGui::TextDisabled("Applied when the feed connects.");

    set_video_options(o);
}

// ── Video picking ─────────────────────────────────────────────────────────────
//
// A click on the picture, or a click dragged into a box, handed to whatever
// plugins registered for it. The gesture is read over the drawn image rect
// rather than the window, so the letterbox bars are dead space and the
// coordinates a handler receives are in the frame, not on the screen.

// Below this much travel the gesture is a click, above it a box. Enough to
// absorb the shake of a firm click without swallowing a deliberate small box.
static constexpr float PICK_DRAG_MIN_PX = 5.0f;

static bool   s_pick_dragging = false;
static ImVec2 s_pick_from{};      // screen position of the press

// Screen point → frame coordinates, clamped to the picture. A drag that leaves
// the image still resolves against its edge rather than reporting nonsense.
static GcsVideoPoint frame_point(ImVec2 pos, ImVec2 p0, ImVec2 p1)
{
    const float w = (p1.x - p0.x) > 1.0f ? (p1.x - p0.x) : 1.0f;
    const float h = (p1.y - p0.y) > 1.0f ? (p1.y - p0.y) : 1.0f;

    float u = (pos.x - p0.x) / w;
    float v = (pos.y - p0.y) / h;
    u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
    v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);

    // Pixel indices, not a scaled length: the rightmost column of a 1920-wide
    // frame is 1919, and a handler using this to index the image would run off
    // the end on an exact-edge click.
    int x = (int)(u * (float)s_tex_w);
    int y = (int)(v * (float)s_tex_h);
    if (x >= s_tex_w) x = s_tex_w - 1;
    if (y >= s_tex_h) y = s_tex_h - 1;
    if (x < 0) x = 0;
    if (y < 0) y = 0;

    return GcsVideoPoint{ u, v, x, y };
}

static void draw_video_picker(const VehicleState& vs, MavlinkSender* sender,
                              ImVec2 p0, ImVec2 p1)
{
    const bool want_click = plugin_has_video_click();
    const bool want_box   = plugin_has_video_box();
    if (!want_click && !want_box) return;   // nobody listening: leave clicks alone
    if (s_tex_w <= 0 || s_tex_h <= 0)  return;

    // The picker covers the whole picture, including the stop button drawn over
    // it. Without this the picker — submitted first — would take the press and
    // leave the stop button dead; with it, a later overlapping item wins.
    ImGui::SetNextItemAllowOverlap();
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##video_pick", { p1.x - p0.x, p1.y - p0.y });

    if (ImGui::IsItemActivated()) {
        s_pick_from     = ImGui::GetMousePos();
        s_pick_dragging = true;
    }

    const ImVec2 now = ImGui::GetMousePos();
    const float  dx  = now.x - s_pick_from.x;
    const float  dy  = now.y - s_pick_from.y;
    const bool   is_box = (dx < 0 ? -dx : dx) > PICK_DRAG_MIN_PX ||
                          (dy < 0 ? -dy : dy) > PICK_DRAG_MIN_PX;

    // Rubber band while the drag is live — in the rail's blue, because this is
    // the plugin system reaching onto the feed.
    if (s_pick_dragging && want_box && ImGui::IsItemActive() && is_box) {
        ImDrawList*  dl = ImGui::GetWindowDrawList();
        const ImVec2 a  = { s_pick_from.x < now.x ? s_pick_from.x : now.x,
                            s_pick_from.y < now.y ? s_pick_from.y : now.y };
        const ImVec2 b  = { s_pick_from.x < now.x ? now.x : s_pick_from.x,
                            s_pick_from.y < now.y ? now.y : s_pick_from.y };
        dl->AddRectFilled(a, b, ui_col(plugin_accent(), 0.14f));
        ui_frame(dl, a, b, ui_col(plugin_accent()));
    }

    if (!ImGui::IsItemDeactivated() || !s_pick_dragging) return;
    s_pick_dragging = false;

    PluginContext ctx = center_view_plugin_context(vs, sender);

    if (is_box) {
        if (!want_box) return;
        const GcsVideoPoint a = frame_point(s_pick_from, p0, p1);
        const GcsVideoPoint b = frame_point(now, p0, p1);

        // Handed over as top-left / bottom-right whichever way it was dragged;
        // a handler should not have to sort corners before using them.
        GcsVideoBox box;
        box.min = GcsVideoPoint{ a.u < b.u ? a.u : b.u, a.v < b.v ? a.v : b.v,
                              a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y };
        box.max = GcsVideoPoint{ a.u < b.u ? b.u : a.u, a.v < b.v ? b.v : a.v,
                              a.x < b.x ? b.x : a.x, a.y < b.y ? b.y : a.y };
        box.frame_w = s_tex_w;
        box.frame_h = s_tex_h;
        plugin_video_box(ctx, box);
    } else {
        if (!want_click) return;
        GcsVideoClick click;
        click.at      = frame_point(now, p0, p1);
        click.frame_w = s_tex_w;
        click.frame_h = s_tex_h;
        plugin_video_click(ctx, click);
    }
}

// ── GO HERE ───────────────────────────────────────────────────────────────────
//
// The map draws the GO HERE menu and hands back a point; the send happens
// here, where the sender is.

// Keyed by vehicle rather than held flat: a target belongs to the aircraft it
// was sent to, and two airframes that both shipped as sysid 1 on separate links
// are exactly the case a bare sysid would merge. See vehicle_ui_state.hpp.
static VehicleUiState<GotoTargetState> s_goto_state;
static GotoTargetState& goto_state() { return *s_goto_state; }

// Can this vehicle be given a position target right now, and if not, why?
//
// Both halves of that answer come from the vehicle's firmware profile: which
// mode accepts SET_POSITION_TARGET_GLOBAL_INT is a per-stack fact, and on PX4
// the honest answer is "none of them, not the way this GCS sends it".
static Capability goto_capability(const VehicleState& vs)
{
    if (!vs.has_heartbeat) return { false, "NO LINK" };
    return firmware_profile(vs).position_target(vs);
}

// ── draw_center_view ──────────────────────────────────────────────────────────

void draw_center_view(const VehicleState& vs, MavlinkSender* sender,
                      MissionPickState* pick,
                      const std::vector<MapVehicle>* fleet)
{
    const GcsLayout l = GcsLayout::compute();

    // Escape is the way out that does not require finding the button again.
    // Skipped while a popup owns the key, or it would close both at once —
    // and while the 3D map is picking a GO HERE point, whose Esc cancels it.
    if ((s_video_full || s_map_full) &&
        !map3d_picking_goto() &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId |
                                     ImGuiPopupFlags_AnyPopupLevel) &&
        ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        s_video_full = false;
        s_map_full   = false;
    }

    // Windowed, the rail has a column of its own and the picture ends where
    // that column starts. Fullscreen, the band is the whole window below the
    // topbar and the rail floats over the picture's right edge — there are no
    // sidebars left to take the width from, and covering a strip of feed beats
    // shrinking all of it.
    const bool  full     = center_view_video_fullscreen();
    const bool  map_full = center_view_map_fullscreen();

    // SWARM takes the whole window below the topbar; this view keeps only its
    // header, stretched across it, and the map in the swarm layout's corner.
    const bool  swarm    = center_view_swarm();

    // Map fullscreen takes the right sidebar's width and the rail's column and
    // gives both to the map, leaving the left sidebar where it is. So the band
    // starts where it always did and runs to the right edge of the screen.
    const float band_x = (full || swarm) ? 0.0f : l.center_x;
    const float band_w = (full || swarm) ? ImGui::GetIO().DisplaySize.x
                       : map_full ? ImGui::GetIO().DisplaySize.x - l.left_w
                                  : l.band_w;
    const float pane_w = (full || map_full) ? band_w : l.center_w;
    // A narrow layout has no rail column, but fullscreen floats the rail over
    // the feed regardless, at its usual width.
    const float rail_w = full ? PLUGIN_RAIL_W + ui_panel_gap() : l.plugin_w;
    const float rail_x = full ? band_x + band_w - rail_w : l.plugin_x;
    const CenterMode mode = shown_mode(l);

    // ── Poll GStreamer bus for errors / EOS ───────────────────────────────────
    {
        // Said once when a feed is lost, not at every retry: a camera left
        // switched off would otherwise fill the log every ten seconds.
        static bool s_lost = false;
        VideoState prev = s_vp.state.load(std::memory_order_acquire);
        video_player_poll(s_vp);
        VideoState cur  = s_vp.state.load(std::memory_order_acquire);
        if (prev != cur && (cur == VideoState::Error || cur == VideoState::Waiting)) {
            delete_texture();
            if (cur == VideoState::Error)
                gcs_log("video error: %s", s_vp.error_msg);
            else if (!s_lost)
                gcs_log("video lost: %s; reconnecting", s_vp.error_msg);
            s_lost = s_lost || cur == VideoState::Waiting;
        }
        if (cur == VideoState::Playing && prev != VideoState::Playing && s_lost) {
            gcs_log("video back");
            s_lost = false;
        }
        if (cur == VideoState::Idle) s_lost = false;
    }

    const float HEADER_H = center_header_h();

    // ── Header bar — title + mode toggle buttons ──────────────────────────────
    // Spans the whole middle band (video + plugin rail), not just the video, so
    // the mode buttons stay pinned to the right edge whichever mode is showing.
    ImGui::SetNextWindowPos ({band_x, l.top}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({band_w, HEADER_H}, ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, g_theme.bg_topbar);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    if (ImGui::Begin("##cv_header", nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove     | ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse)) {

        // Mode buttons — right-aligned segmented control. The feed's caption
        // names what the next press does rather than what is on screen: with
        // the feed already alone in the centre view, that press is the
        // fullscreen toggle, and a button that still read VIDEO would give no
        // hint that a second press does anything at all.
        //
        // A narrow screen has only the two fullscreens and SWARM: MAP + VIDEO
        // is gone, and so is the way out of fullscreen, there being nothing
        // windowed to go back to.
        //
        // "###" so the ImGui id comes from the suffix alone — a caption that
        // changes under the cursor must not change the item's identity, or the
        // press in progress is lost.
        const char* video_label =
            l.narrow                          ? "VIDEO FULL###m0"
          : full                              ? "EXIT FULL###m0"
          : (s_mode == CenterMode::VideoOnly) ? "VIDEO FULL###m0"
                                              : "VIDEO###m0";
        const char* map_label =
            l.narrow                          ? "MAP FULL###m1"
          : map_full                          ? "EXIT FULL###m1"
          : (s_mode == CenterMode::MapOnly)   ? "MAP FULL###m1"
                                              : "MAP###m1";
        const char* swarm_label = swarm ? "EXIT SWARM###m3" : "SWARM###m3";
        const char*  btn_labels[] = { video_label, map_label, "MAP + VIDEO###m2",
                                      swarm_label };
        CenterMode btn_modes[] = {
            CenterMode::VideoOnly, CenterMode::MapOnly, CenterMode::MapAndVideo,
            CenterMode::Swarm };
        if (l.narrow) {
            btn_labels[2] = swarm_label;
            btn_modes[2]  = CenterMode::Swarm;
        }
        constexpr float BTN_W = 108.f, BTN_H = 22.f, BTN_GAP = 3.f;
        const int       N = l.narrow ? 3 : 4;
        const float     btns_total = BTN_W * N + BTN_GAP * (N - 1);
        const float     btns_x     = band_w - btns_total - 8.f;

        // Title strip: what the centre column is currently showing. Cut off
        // short of the buttons — at the narrowest centre the longest titles
        // would run under the first one.
        {
            ImDrawList*  dl = ImGui::GetWindowDrawList();
            const ImVec2 wp = ImGui::GetWindowPos();
            const char*  title =
                swarm                           ? "SWARM \xe2\x80\x94 FLEET CONTROL"
              : full && l.narrow                ? "SENSOR FEED \xe2\x80\x94 FULLSCREEN"
              : full                            ? "SENSOR FEED \xe2\x80\x94 FULLSCREEN  [ESC]"
              : map_full && l.narrow            ? "CARTOGRAPH \xe2\x80\x94 FULLSCREEN"
              : map_full                        ? "CARTOGRAPH \xe2\x80\x94 FULLSCREEN  [ESC]"
              : (mode == CenterMode::VideoOnly) ? "SENSOR FEED"
              : (mode == CenterMode::MapOnly)   ? (map_view_is_3d() ? "CARTOGRAPH \xe2\x80\x94 3D / TERRAIN"
                                                                    : "CARTOGRAPH \xe2\x80\x94 2D / NORTH-UP")
                                                : "SENSOR FEED / CARTOGRAPH";
            // The strip runs on under the buttons; only the title stops. It
            // is placed where ui_panel_header_at() would put it.
            // In Rounded it has the same gap round it as the cards below.
            const float  g = ui_panel_gap() * 0.5f;
            const ImVec2 hp = { wp.x + g, wp.y + g };
            ui_panel_header_at(dl, hp, band_w - g * 2.0f, nullptr, nullptr,
                               1.0f, HEADER_H - g * 2.0f);
            // Edged as they are too: on a light theme strip and backdrop are one colour.
            if (ui_rounded())
                ui_frame(dl, hp, { wp.x + band_w - g, wp.y + HEADER_H - g },
                         ImGui::GetColorU32(ImGuiCol_Border), ui_round_control());
            ImFont* fm = g_font_micro ? g_font_micro : ImGui::GetFont();
            dl->PushClipRect(wp, { wp.x + btns_x - 6.0f, wp.y + HEADER_H }, true);
            ui_tracked_text(dl, fm, UI_SZ_MICRO,
                            { hp.x + 12.0f, wp.y + (HEADER_H - UI_SZ_MICRO) * 0.5f - 1.0f },
                            ui_col_accent(), title);
            dl->PopClipRect();
        }

        for (int i = 0; i < N; ++i) {
            ImGui::SetCursorPos({ btns_x + i * (BTN_W + BTN_GAP),
                                  (HEADER_H - BTN_H) * 0.5f });
            if (ui_tab_button(btn_labels[i], { BTN_W, BTN_H }, mode == btn_modes[i],
                              /*on_strip=*/true)) {
                // Pressing a mode button while that mode is already showing is
                // its fullscreen toggle; any other button drops out of both.
                // Narrow, the fullscreens are all there is, so the buttons only
                // choose between them and leave the windowed state as it was.
                const bool second_press = (s_mode == btn_modes[i]);
                if (l.narrow && btn_modes[i] != CenterMode::Swarm) {
                    // nothing to toggle
                } else if (btn_modes[i] == CenterMode::VideoOnly && second_press) {
                    s_video_full = !s_video_full;
                    s_map_full   = false;
                } else if (btn_modes[i] == CenterMode::MapOnly && second_press) {
                    s_map_full   = !s_map_full;
                    s_video_full = false;
                } else {
                    s_video_full = false;
                    s_map_full   = false;
                }
                if (btn_modes[i] == CenterMode::Swarm) {
                    // SWARM is a place to go and come back from: a second
                    // press returns to whichever view it was entered from.
                    if (second_press) {
                        s_mode = s_pre_swarm_mode;
                    } else {
                        s_pre_swarm_mode = s_mode;
                        s_mode = CenterMode::Swarm;
                    }
                } else {
                    s_mode = btn_modes[i];
                }
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    // ── Compute content area (below header) ───────────────────────────────────
    const float content_top = l.top + HEADER_H;
    const float content_h   = l.total_h - HEADER_H;

    // A pane on its own, or fullscreen, has the whole content area. Together
    // they take the layout's split: stacked, or side by side on a wide screen,
    // and in either case the feed's window may be bigger than its 16:9
    // picture — the fit below letterboxes the rest.
    LayoutRect vid_r = { band_x, content_top, pane_w, content_h };
    LayoutRect map_r = vid_r;
    if (mode == CenterMode::MapAndVideo) {
        vid_r = l.split.video;
        map_r = l.split.map;
    }

    // SWARM keeps the corner below its band for the map, and lets the feed in
    // beside it only while the map keeps a usable size — so a small fleet gets
    // both, and one whose cards have taken the width gets the map alone.
    bool swarm_video_ok = false, swarm_video = false;
    if (swarm) {
        const SwarmLayout& sl = swarm_layout();
        map_r = { sl.right_x, sl.map_y, sl.right_w, sl.map_h };
        swarm_video_ok = swarm_video_fits(map_r, layout_glyph_w());
        swarm_video    = swarm_video_ok && s_swarm_video;
        if (swarm_video) {
            const CenterSplit sp = split_center(map_r);
            vid_r = sp.video;
            map_r = sp.map;
        }
    }
    // Rounded's cards. Their windows, and what is drawn in them, all work from
    // these two rectangles.
    for (LayoutRect* r : { &vid_r, &map_r }) {
        ImVec2 pos = { r->x, r->y }, size = { r->w, r->h };
        ui_panel_inset(pos, size);
        *r = { pos.x, pos.y, size.x, size.y };
    }
    const float vid_w = vid_r.w, vid_h = vid_r.h;

    // From the edge of one to the far edge of the other, whichever are showing.
    const bool shows_map = mode != CenterMode::VideoOnly || swarm;
    const bool shows_vid = (mode != CenterMode::MapOnly && !swarm) || swarm_video;
    const LayoutRect& a = shows_map ? map_r : vid_r;
    const LayoutRect& b = shows_vid ? vid_r : map_r;
    s_span_x = std::min(a.x, b.x);
    s_span_w = std::max(a.x + a.w, b.x + b.w) - s_span_x;

    // ── Video window ──────────────────────────────────────────────────────────
    if ((mode != CenterMode::MapOnly && !swarm) || swarm_video) {
    ImGui::SetNextWindowPos ({ vid_r.x, vid_r.y }, ImGuiCond_Always);
    ImGui::SetNextWindowSize({ vid_w,  vid_h       }, ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, bg_video());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,  { 0.0f, 0.0f });
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, ui_round_panel());

    const ImGuiWindowFlags win_flags =
        ImGuiWindowFlags_NoTitleBar          |
        ImGuiWindowFlags_NoResize            |
        ImGuiWindowFlags_NoMove              |
        ImGuiWindowFlags_NoScrollbar         |
        ImGuiWindowFlags_NoScrollWithMouse   |
        // Clicking the picture must not raise it above the plugin rail floating
        // on top of it — submission order is what stacks these, and focus would
        // otherwise override it for every frame after the first click.
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    if (ImGui::Begin("##video", nullptr, win_flags)) {
        const VideoState state = s_vp.state.load(std::memory_order_acquire);

        // Feed banner — drawn last so it sits over the frame (see below).
        const ImVec2 vwp = ImGui::GetWindowPos();

        // ── Playing ───────────────────────────────────────────────────────────
        if (state == VideoState::Playing) {
            upload_frame();

            if (s_tex_id) {
                // Fit the frame inside the window while preserving aspect ratio
                // (letterbox / pillarbox — never stretch).
                const float src_aspect = (float)s_tex_w / (float)s_tex_h;
                const float win_aspect = vid_w / vid_h;

                float draw_w, draw_h;
                if (src_aspect >= win_aspect) {
                    draw_w = vid_w;
                    draw_h = vid_w / src_aspect;
                } else {
                    draw_h = vid_h;
                    draw_w = vid_h * src_aspect;
                }

                const ImVec2 wp = ImGui::GetWindowPos();
                const float  ox = (vid_w - draw_w) * 0.5f;
                const float  oy = (vid_h - draw_h) * 0.5f;
                const ImVec2 p0 = { wp.x + ox,          wp.y + oy          };
                const ImVec2 p1 = { wp.x + ox + draw_w, wp.y + oy + draw_h };
                ImGui::GetWindowDrawList()->AddImage(
                    (ImTextureID)(intptr_t)s_tex_id, p0, p1);

                // Picking is submitted before the banner's STOP VIDEO so the
                // button wins the overlap: ImGui hands hover to the last item
                // under the cursor, and the picker covers the whole picture.
                draw_video_picker(vs, sender, p0, p1);
            }

        // ── Connecting ────────────────────────────────────────────────────────
        // ── Connecting, or waiting to try again ───────────────────────────────
        } else if (state == VideoState::Connecting || state == VideoState::Waiting) {
            const ImVec2 wsz = ImGui::GetWindowSize();
            char msg[64];
            if (state == VideoState::Waiting)
                std::snprintf(msg, sizeof(msg), "RECONNECTING IN %d S", video_player_retry_in_s(s_vp));
            else
                std::snprintf(msg, sizeof(msg), "CONNECTING...");
            const ImVec2 tsz = ImGui::CalcTextSize(msg);
            ImGui::SetCursorPos({ (wsz.x - tsz.x) * 0.5f,
                                  (wsz.y - tsz.y) * 0.5f });
            ImGui::TextDisabled("%s", msg);

            float y = (wsz.y + tsz.y) * 0.5f + 6.0f;

            // A UDP feed in another codec or payload may give no error, only no picture.
            if (std::strncmp(s_vp.url, "udp://", 6) == 0) {
                char hint[128];
                const int detect = s_vp.detect.load(std::memory_order_acquire);
                if (detect == VideoPlayer::Found)
                    std::snprintf(hint, sizeof(hint), "Found %s. Waiting for a picture.",
                                  video_format_name(s_vp.found));
                else if (s_vp.opts.payload != (int)VideoPayload::Auto)
                    std::snprintf(hint, sizeof(hint), "Expecting %s. Change it under DECODER SETTINGS.",
                                  video_format_name(s_vp.opts));
                else if (detect == VideoPlayer::Looking && s_vp.udp_packets.load(std::memory_order_relaxed))
                    std::snprintf(hint, sizeof(hint), "Receiving packets. Working out the format.");
                else
                    std::snprintf(hint, sizeof(hint), "No packets received yet.");
                ImGui::SetCursorPos({ (wsz.x - ImGui::CalcTextSize(hint).x) * 0.5f, y });
                ImGui::TextDisabled("%s", hint);
                y += tsz.y + 6.0f;
            }

            // Why the last attempt failed, under it, while there is one.
            if (s_vp.error_msg[0]) {
                const float wrap_w = std::min(wsz.x - 32.0f, 420.0f);
                const ImVec2 esz = ImGui::CalcTextSize(s_vp.error_msg, nullptr, false, wrap_w);
                ImGui::SetCursorPos({ (wsz.x - esz.x) * 0.5f, y });
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap_w);
                ImGui::TextColored(col_error_alt(), "%s", s_vp.error_msg);
                ImGui::PopTextWrapPos();
            }

            // Stopping, which also stops the retrying, is STOP VIDEO in the banner.

        // ── Idle / Error — configuration form ─────────────────────────────────
        } else {
            const ImVec2 wsz    = ImGui::GetWindowSize();
            const bool   is_err = (state == VideoState::Error);

            // The decoder settings open to the right of the form, and the two
            // are centred as a pair. Both give up width in a narrow pane.
            static bool     s_opts_open = false;
            constexpr float FORM_W = 340.0f, OPTS_W = 320.0f, GAP = 12.0f, EDGE = 12.0f;
            const float fit    = std::min(1.0f, (wsz.x - 2.0f * EDGE - GAP) / (FORM_W + OPTS_W));
            const float form_w = s_opts_open ? std::floor(FORM_W * fit) : FORM_W;
            const float opts_w = std::floor(OPTS_W * fit);
            const float all_w  = s_opts_open ? form_w + GAP + opts_w : form_w;

            // Each centred on its height as last drawn. Never up under the
            // banner when the pane is short.
            const float  top      = UI_HEADER_H + 8.0f;
            const float  form_x   = std::floor((wsz.x - all_w) * 0.5f);
            static float s_form_h = 100.0f;
            ImGui::SetCursorPos({ form_x, std::max(top, (wsz.y - s_form_h) * 0.5f) });
            bool toggle_opts = false;   // after the frame: the widths above are for this one
            ImGui::BeginGroup();

            // ── Protocol selector ─────────────────────────────────────────────
            const char* const proto_labels[] = { "RTSP", "UDP" };
            const char* const proto_prefixes[] = { "rtsp://", "udp://" };
            for (int i = 0; i < 2; ++i) {
                if (i > 0) ImGui::SameLine(0, 4);
                if (ui_tab_button(proto_labels[i], { 80.0f, 24.0f }, s_proto_sel == i)) {
                    s_proto_sel = i;
                    // Replace only if the current url matches the old prefix
                    const char* old_pfx = proto_prefixes[1 - i];
                    if (std::strncmp(s_url_buf, old_pfx, std::strlen(old_pfx)) == 0)
                        std::snprintf(s_url_buf, sizeof(s_url_buf),
                                      "%s%s", proto_prefixes[i],
                                      s_url_buf + std::strlen(old_pfx));
                }
            }

            // ── URL input ─────────────────────────────────────────────────────
            ImGui::Spacing();
            ImGui::SetNextItemWidth(form_w);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ui_round_control());
            ImGui::InputText("##video_url", s_url_buf, sizeof(s_url_buf));
            ImGui::PopStyleVar();

            // ── Decoder settings, opened to the right ─────────────────────────
            ImGui::Spacing();
            if (ui_grid_button("DECODER SETTINGS##video_opts", { form_w, 22.0f }, s_opts_open))
                toggle_opts = true;

            // ── Error message ─────────────────────────────────────────────────
            if (is_err) {
                ImGui::Spacing();
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + form_w);
                ImGui::TextColored(col_error_alt(),
                                   "ERROR: %s", s_vp.error_msg);
                ImGui::PopTextWrapPos();
            }

            // ── Connect button ────────────────────────────────────────────────
            ImGui::Spacing();
            if (ui_grid_button("CONNECT##video", { form_w, 26.0f })) {
                start_feed(s_url_buf);
                gcs_log("video: connecting to %s", s_vp.url);
            }

            ImGui::EndGroup();
            s_form_h = ImGui::GetItemRectSize().y;

            if (s_opts_open) {
                static float s_opts_h = 360.0f;
                const float  max_h = std::max(80.0f, wsz.y - top - 8.0f);
                ImGui::SetCursorPos({ form_x + form_w + GAP,
                                      std::max(top, (wsz.y - std::min(s_opts_h, max_h)) * 0.5f) });
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 10.0f, 8.0f });
                ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ui_round_control());
                // As tall as what is in it, and scrolling once the pane is shorter.
                ImGui::SetNextWindowSizeConstraints({ opts_w, 0.0f }, { opts_w, max_h });
                if (ImGui::BeginChild("##video_opts_panel", { opts_w, 0.0f },
                                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY |
                                      ImGuiChildFlags_AlwaysAutoResize))
                    draw_video_options(ImGui::GetContentRegionAvail().x);
                ImGui::EndChild();
                ImGui::PopStyleVar(2);
                s_opts_h = ImGui::GetItemRectSize().y;
            }
            if (toggle_opts) s_opts_open = !s_opts_open;
        }

        // ── Feed banner ───────────────────────────────────────────────────────
        // Semi-transparent strip over the top of the frame: source on the left,
        // pipeline state on the right, with a live REC pip while streaming.
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const char* state_s = (state == VideoState::Playing)    ? "LIVE"
                                : (state == VideoState::Connecting) ? "ACQUIRING"
                                : (state == VideoState::Waiting)    ? "RETRYING"
                                : (state == VideoState::Error)      ? "FAULT"
                                                                    : "STANDBY";
            char meta[128];
            snprintf(meta, sizeof(meta), "%s \xc2\xb7 %s",
                     s_vp.url[0] ? s_vp.url : "NO SOURCE", state_s);
            // Fullscreen, the rail sits over the right end of the banner, so
            // the meta is measured against the width it leaves free — the state
            // word is the part worth reading, and behind the rail it would not
            // be read at all. Windowed, the rail is beside the picture and the
            // banner has its whole width.
            const float banner_w = full ? vid_w - rail_w : vid_w;
            ui_panel_header_at(dl, vwp, vid_w, "EO / IR FEED \xe2\x80\x94 FWD",
                               nullptr, 0.82f);
            {
                ImFont*     fm = g_font_micro ? g_font_micro : ImGui::GetFont();
                const float mw = ui_tracked_width(fm, UI_SZ_MICRO, meta);
                ui_tracked_text(dl, fm, UI_SZ_MICRO,
                                { vwp.x + banner_w - mw - 8.0f,
                                  vwp.y + (UI_HEADER_H - UI_SZ_MICRO) * 0.5f - 1.0f },
                                ui_col_label(), meta);
            }

            // Blinking REC pip while the pipeline is running.
            if (state == VideoState::Playing && fmodf((float)ImGui::GetTime(), 1.4f) < 0.9f) {
                ImFont*     fm  = g_font_micro ? g_font_micro : ImGui::GetFont();
                const float mw  = ui_tracked_width(fm, UI_SZ_MICRO, meta);
                const ImVec2 c  = { vwp.x + banner_w - mw - 20.0f,
                                    vwp.y + UI_HEADER_H * 0.5f };
                dl->AddCircleFilled(c, 3.0f, ui_col(g_theme.col_error));
            }

            // STOP VIDEO, beside the state, whenever there is a feed to stop:
            // playing, connecting, or waiting to reconnect (it stops the
            // retrying too). Left of the REC pip's place, so the two never meet.
            if (state == VideoState::Playing || state == VideoState::Connecting ||
                state == VideoState::Waiting) {
                ImFont*      fm    = g_font_micro ? g_font_micro : ImGui::GetFont();
                const char*  label = "STOP VIDEO";
                const float  mw    = ui_tracked_width(fm, UI_SZ_MICRO, meta);
                const float  lw    = ui_tracked_width(fm, UI_SZ_MICRO, label);
                const ImVec2 bsz   = { lw + 16.0f, UI_HEADER_H - 8.0f };
                const ImVec2 b0    = { vwp.x + banner_w - mw - 32.0f - bsz.x,
                                       vwp.y + (UI_HEADER_H - bsz.y) * 0.5f };
                const ImVec2 b1    = { b0.x + bsz.x, b0.y + bsz.y };

                ImGui::SetCursorScreenPos(b0);
                const bool hit = ImGui::InvisibleButton("##stop_video", bsz);
                const bool hov = ImGui::IsItemHovered();
                if (hov) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    ImGui::SetTooltip(state == VideoState::Playing ? "Stop the feed"
                                                                   : "Stop connecting to the feed");
                }
                const ImU32 red = ui_col(g_theme.col_error);
                dl->AddRectFilled(b0, b1, ui_col(g_theme.col_error, hov ? 0.30f : 0.12f),
                                  ui_round_control());
                dl->AddRect(b0, b1, ui_col(g_theme.col_error, hov ? 1.0f : 0.6f),
                            ui_round_control());
                ui_tracked_text(dl, fm, UI_SZ_MICRO,
                                { b0.x + 8.0f, vwp.y + (UI_HEADER_H - UI_SZ_MICRO) * 0.5f - 1.0f },
                                red, label);
                if (hit) {
                    gcs_log(state == VideoState::Playing ? "video stream stopped"
                                                         : "video connection cancelled");
                    stop_feed();
                }
            }
        }
        ui_panel_round_picture(ImGui::GetWindowPos(), ImGui::GetWindowSize());
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    } // end if (s_mode != MapOnly)

    // ── Map ───────────────────────────────────────────────────────────────────
    if (mode != CenterMode::VideoOnly) {
        const std::vector<MissionItem>* map_mission =
            (pick && pick->edit_mission) ? pick->edit_mission
            : (vs.has_mission           ? &vs.mission : nullptr);

        GotoTargetState& s_goto = goto_state();
        const Capability goto_cap = goto_capability(vs);
        s_goto.connected     = vs.has_heartbeat;
        s_goto.sendable      = goto_cap.supported;
        s_goto.reason        = goto_cap.reason;
        s_goto.current_alt_m = vs.alt_rel;

        s_map_x = map_r.x;
        s_map_y = map_r.y;
        s_map_w = map_r.w;
        s_map_h = map_r.h;

        draw_map_view(vs.lat, vs.lon, vs.has_global_pos,
                      (float)vs.heading, vs.has_vfr,
                      s_map_x, s_map_y,
                      s_map_w, s_map_h,
                      map_mission, pick,
                      vs.alt_rel, vs.groundspeed, &s_goto, fleet,
                      vs.has_fence && !vs.fence_params.disabled() ? &vs.fence : nullptr);

        // Consume the map's request. Guarded again rather than trusting the
        // menu's own check: the flags it read were a frame old, and a mode
        // change between the click and here would otherwise send a target into
        // a vehicle that will drop it.
        if (s_goto.requested) {
            s_goto.requested = false;
            if (sender && s_goto.sendable) {
                send_goto(*sender, vs, s_goto.req_lat, s_goto.req_lon, s_goto.req_alt_m);
                s_goto.has_target   = true;
                s_goto.target_lat   = s_goto.req_lat;
                s_goto.target_lon   = s_goto.req_lon;
                s_goto.target_alt_m = s_goto.req_alt_m;
                gcs_log("go here \xe2\x86\x92 %.6f, %.6f at %.1f m",
                        s_goto.req_lat, s_goto.req_lon,
                        (double)s_goto.req_alt_m);
            } else {
                gcs_log("go here ignored \xe2\x80\x94 %s",
                        s_goto.reason ? s_goto.reason : "no link");
            }
        }
    }

    // ── SWARM feed toggle ─────────────────────────────────────────────────────
    // A small window of its own over the map's top-right corner, submitted
    // after the map — which never comes to the front — so it stays on top.
    // Not drawn at all while the feed would not fit: there is nothing to offer.
    if (swarm && swarm_video_ok) {
        constexpr float TOG_W = 72.0f, TOG_H = 22.0f, TOG_M = 8.0f;
        ImGui::SetNextWindowPos({ map_r.x + map_r.w - TOG_W - TOG_M, map_r.y + TOG_M },
                                ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,    { 0.0f, 0.0f });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32_BLACK_TRANS);
        if (ImGui::Begin("##swarm_video_toggle", nullptr,
                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                ImGuiWindowFlags_NoMove     | ImGuiWindowFlags_NoScrollbar |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                ImGuiWindowFlags_NoNavFocus)) {
            if (ui_tab_button("VIDEO##swarm_video", { TOG_W, TOG_H }, s_swarm_video))
                s_swarm_video = !s_swarm_video;
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }

    // ── Plugin rail ───────────────────────────────────────────────────────────
    // Drawn last either way: in its own column that costs nothing to overlap,
    // and fullscreen as an overlay over the feed — where being last is what
    // puts it on top, and what keeps the buttons reachable without dropping out
    // of fullscreen first.
    // The rail is one of the things map-fullscreen trades away for map width.
    if (!map_full && !swarm)
        draw_plugin_rail(vs, sender, rail_x, content_top, rail_w, content_h,
                         full);
}

// ── center_view_shutdown ──────────────────────────────────────────────────────
// Called from main() before the OpenGL context is destroyed.

void center_view_shutdown()
{
    video_player_stop(s_vp);
    delete_texture();
}

bool center_view_video_fullscreen()
{
    const GcsLayout l = GcsLayout::compute();
    return shown_mode(l) == CenterMode::VideoOnly && (s_video_full || l.narrow);
}

bool center_view_swarm()
{
    return s_mode == CenterMode::Swarm;
}

bool center_view_map_fullscreen()
{
    const GcsLayout l = GcsLayout::compute();
    return shown_mode(l) == CenterMode::MapOnly && (s_map_full || l.narrow);
}

void center_view_span(float& x, float& w) { x = s_span_x; w = s_span_w; }

void center_view_map_rect(float& x, float& y, float& w, float& h)
{
    x = s_map_x; y = s_map_y; w = s_map_w; h = s_map_h;
}

// ── Plugin context ────────────────────────────────────────────────────────────

PluginContext center_view_plugin_context(const VehicleState& vs,
                                         MavlinkSender* sender)
{
    const bool playing =
        s_vp.state.load(std::memory_order_acquire) == VideoState::Playing;

    PluginContext ctx{};
    ctx.vehicle = &vs;
    ctx.sender  = sender;
    // Frame size comes from the uploaded texture rather than s_vp, which would
    // need the frame lock for a number the caller only reads.
    ctx.camera.size      = sizeof(GcsCamera);
    ctx.camera.streaming = playing;
    ctx.camera.url       = s_vp.url;
    ctx.camera.frame_w   = playing ? s_tex_w : 0;
    ctx.camera.frame_h   = playing ? s_tex_h : 0;
    return ctx;
}

// ── Camera API exposed to plugins (plugins/fbp_plugin.h) ──────────────────────
//
// UI-thread only, which is where plugins run: they touch the GStreamer pipeline
// and the GL texture, neither of which is safe from another thread.

void gcs_camera_start(const char* url)
{
    if (!url || !*url) {
        gcs_log("camera: empty url");
        return;
    }
    start_feed(url);
    gcs_log("camera: connecting to %s", s_vp.url);
}

void gcs_camera_stop()
{
    stop_feed();
}

bool gcs_camera_snapshot(const char* path)
{
    if (!path || !*path) {
        gcs_log("snapshot: no path");
        return false;
    }

    // Copy under the lock and encode outside it — PNG compression takes long
    // enough that holding frame_mtx would stall the decode thread.
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    {
        std::lock_guard<std::mutex> lk(s_vp.frame_mtx);
        if (s_vp.frame_w <= 0 || s_vp.frame_h <= 0 || s_vp.frame_data.empty()) {
            gcs_log("snapshot: no frame");
            return false;
        }
        w   = s_vp.frame_w;
        h   = s_vp.frame_h;
        rgb = s_vp.frame_data;
    }

    // A bare file name goes in the operator's snapshot folder; a path that says
    // where it wants to be is taken at its word.
    std::filesystem::path out(path);
    if (out.is_relative()) out = std::filesystem::path(save_dir("snapshots")) / out;
    std::error_code ec;
    std::filesystem::create_directories(out.parent_path(), ec);

    if (!stbi_write_png(out.string().c_str(), w, h, 3, rgb.data(), w * 3)) {
        gcs_log("snapshot: write failed (%s)", out.string().c_str());
        return false;
    }
    gcs_log("snapshot: %s", out.string().c_str());
    return true;
}
