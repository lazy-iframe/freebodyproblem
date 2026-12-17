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


#include "frontend/source/video_player.hpp"
#include "frontend/source/app_log.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

#ifdef __APPLE__
#  include <climits>          // PATH_MAX
#  include <cstdlib>          // realpath, setenv, getenv
#  include <sys/stat.h>
#  include <mach-o/dyld.h>    // _NSGetExecutablePath
#endif

// ── gst_init / gst_deinit wrappers ───────────────────────────────────────────

#ifdef __APPLE__
// Inside the .app, GStreamer is the copy of GStreamer.framework in
// Contents/Frameworks. Its plugins, the plugin scanner and GIO's modules are
// pointed at explicitly rather than left to GStreamer's own relocation logic,
// and the registry is kept apart from any other GStreamer on the machine —
// Homebrew's shares ~/.cache/gstreamer-1.0, and a registry naming another
// installation's plugins is how one ends up loading two copies of libgstreamer.
//
// Each is set only if not already in the environment, so GST_* overrides from
// a shell still win, and nothing at all is set outside a bundle (a build-tree
// run uses whatever GStreamer it was linked against).
static void use_bundled_gstreamer()
{
    char raw[PATH_MAX] = {};
    uint32_t size = sizeof(raw);
    if (_NSGetExecutablePath(raw, &size) != 0) return;
    char exe[PATH_MAX] = {};
    if (!realpath(raw, exe)) return;

    std::string dir = exe;
    dir = dir.substr(0, dir.find_last_of('/'));
    const std::string root = dir + "/../Frameworks/GStreamer.framework/Versions/1.0";

    struct stat st{};
    if (stat((root + "/lib/gstreamer-1.0").c_str(), &st) != 0) return;

    setenv("GST_PLUGIN_SYSTEM_PATH_1_0", (root + "/lib/gstreamer-1.0").c_str(), 0);
    const std::string scanner = root + "/libexec/gstreamer-1.0/gst-plugin-scanner";
    if (stat(scanner.c_str(), &st) == 0)
        setenv("GST_PLUGIN_SCANNER_1_0", scanner.c_str(), 0);
    const std::string gio = root + "/lib/gio/modules";
    if (stat(gio.c_str(), &st) == 0)
        setenv("GIO_EXTRA_MODULES", gio.c_str(), 0);

    if (const char* home = getenv("HOME")) {
        const std::string reg = std::string(home) +
            "/Library/Caches/freebodyproblem/gstreamer-registry.bin";
        setenv("GST_REGISTRY_1_0", reg.c_str(), 0);
    }
}
#endif

void video_player_init()
{
#ifdef __APPLE__
    use_bundled_gstreamer();
#endif
    gst_init(nullptr, nullptr);
}

void video_player_shutdown()
{
    gst_deinit();
}

// ── appsink new-sample callback ───────────────────────────────────────────────
//
// Runs in GStreamer's streaming thread.  Copies the decoded RGB frame into
// the VideoPlayer's double-buffer under the frame_mtx lock, as tightly packed
// rows of w*3 bytes: GStreamer pads each RGB row to a multiple of 4 bytes, and
// a frame whose width makes w*3 no such multiple would otherwise come out
// sheared in the texture and in a snapshot.

// Joining a stream between keyframes, libav's H.265 decoder puts out grey and
// green frames, marked corrupted, until the next one. They are held back until
// the first clean frame, whatever show_corrupt says: that is for damage to a
// picture already up. Not for ever, as a stream might never give a clean one.
static constexpr int64_t HOLD_DAMAGED_US = 10 * G_USEC_PER_SEC;

static bool hold_back(VideoPlayer& vp, GstBuffer* buf)
{
    if (vp.clean_seen) return false;
    if (buf && GST_BUFFER_FLAG_IS_SET(buf, GST_BUFFER_FLAG_CORRUPTED)) {
        const int64_t now = g_get_monotonic_time();
        if (!vp.held_since_us) vp.held_since_us = now;
        if (vp.held_since_us == now)
            gcs_log("video: joined between keyframes, holding damaged frames back until a clean one");
        if (now - vp.held_since_us < HOLD_DAMAGED_US) return true;
    }
    vp.clean_seen = true;
    return false;
}

static GstFlowReturn on_new_sample(GstElement* sink, VideoPlayer* vp)
{
    GstSample* sample = gst_app_sink_pull_sample(GST_APP_SINK(sink));
    if (!sample)
        return GST_FLOW_ERROR;

    GstBuffer* buf  = gst_sample_get_buffer(sample);
    GstCaps*   caps = gst_sample_get_caps(sample);

    if (hold_back(*vp, buf)) {
        gst_sample_unref(sample);
        return GST_FLOW_OK;
    }

    int w = 0, h = 0;
    if (caps) {
        const GstStructure* s = gst_caps_get_structure(caps, 0);
        gst_structure_get_int(s, "width",  &w);
        gst_structure_get_int(s, "height", &h);
    }

    GstMapInfo map;
    if (w > 0 && h > 0 && gst_buffer_map(buf, &map, GST_MAP_READ)) {
        // The rows as the buffer has them: its size over its height, which is
        // the padded stride for the one plane RGB has.
        const size_t row    = (size_t)w * 3;
        const size_t stride = map.size / (size_t)h;
        std::vector<uint8_t> tmp;
        if (stride >= row) {
            // Built outside the lock, then swapped in O(1).
            tmp.resize(row * (size_t)h);
            if (stride == row) {
                std::memcpy(tmp.data(), map.data, tmp.size());
            } else {
                for (int y = 0; y < h; ++y)
                    std::memcpy(tmp.data() + row * y, map.data + stride * y, row);
            }
        }
        gst_buffer_unmap(buf, &map);

        if (!tmp.empty()) {
            vp->last_frame_us.store(g_get_monotonic_time(), std::memory_order_relaxed);
            std::lock_guard<std::mutex> lk(vp->frame_mtx);
            std::swap(vp->frame_data, tmp);
            vp->frame_w   = w;
            vp->frame_h   = h;
            vp->new_frame = true;
            // Transition Connecting → Playing on first frame
            if (vp->state.load(std::memory_order_relaxed) == VideoState::Connecting) {
                gcs_log("video: first picture, %dx%d, %.1f s after connecting", w, h,
                        (double)(g_get_monotonic_time() - vp->started_us) / G_USEC_PER_SEC);
                vp->state.store(VideoState::Playing, std::memory_order_release);
            }
        }
    }

    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

// ── Pipeline builder ──────────────────────────────────────────────────────────
//
// The macOS bundle carries only the GStreamer plugins these pipelines need,
// listed in GCS_GST_PLUGINS in CMakeLists.txt. A new element here needs its
// plugin added there.
//
// Common appsink tail: raw RGB, no sync (low-latency), drop old frames, keep
// at most one buffered sample so the UI always gets the freshest frame.
//
// The descriptions hold no part of the URL. The source is named `src` and
// given its address by property once built: a URL written into the text would
// be parsed as pipeline syntax, and one with a space or a '!' in it could add
// elements of its own.

static constexpr const char* kSink =
    "video/x-raw,format=RGB ! appsink name=videosink drop=true max-buffers=1";

enum class Scheme { None, Rtsp, Udp };

static Scheme url_scheme(const char* url)
{
    if (std::strncmp(url, "rtsp://", 7) == 0)  return Scheme::Rtsp;
    if (std::strncmp(url, "rtsps://", 8) == 0) return Scheme::Rtsp;
    if (std::strncmp(url, "udp://", 6) == 0)   return Scheme::Udp;
    return Scheme::None;
}

// No spaces or control characters: neither has a place in a URL, and both are
// how a pasted line brings something else along with it.
static bool url_clean(const char* url)
{
    for (const unsigned char* p = (const unsigned char*)url; *p; ++p)
        if (*p <= 0x20 || *p == 0x7f) return false;
    return true;
}

// udp://host:port, udp://:port or udp://port. The host is where to listen,
// 0.0.0.0 for every interface; IPv6 in brackets.
static bool parse_udp(const char* url, std::string& host, int& port)
{
    std::string rest = url + 6;
    if (const size_t slash = rest.find('/'); slash != std::string::npos) rest.resize(slash);
    std::string port_s;
    if (!rest.empty() && rest[0] == '[') {
        const size_t close = rest.find(']');
        if (close == std::string::npos) return false;
        host = rest.substr(1, close - 1);
        if (close + 1 < rest.size()) {
            if (rest[close + 1] != ':') return false;
            port_s = rest.substr(close + 2);
        }
    } else if (const size_t colon = rest.rfind(':'); colon != std::string::npos) {
        host   = rest.substr(0, colon);
        port_s = rest.substr(colon + 1);
    } else {
        port_s = rest;
    }
    if (host.empty()) host = "0.0.0.0";
    if (port_s.empty() || port_s.size() > 5) return false;
    for (const char c : port_s) if (c < '0' || c > '9') return false;
    port = std::atoi(port_s.c_str());
    return port > 0 && port <= 65535;
}

// From the source to RGB's converter: what differs between feeds. Put between
// the source and kSink at once, or, for a UDP feed still to be recognised, when
// it has been.
// Caps are spelt out as a capsfilter: a bin's description cannot begin with bare ones.
static std::string middle_desc(Scheme scheme, const VideoOptions& o)
{
    // UDP's codec is the operator's to say, so software means naming libav's decoder
    // for it; auto leaves the choice to decodebin. RTSP always goes through decodebin,
    // told when to keep to software (see build()).
    const bool        h265    = o.codec == (int)VideoCodec::H265;
    const std::string codec   = h265 ? "h265" : "h264";
    const std::string decoder = o.decoder == (int)VideoDecoder::Software ? "avdec_" + codec + " name=vdec"
                                                                         : "decodebin name=dec";
    switch (scheme) {
    // ── RTSP ─────────────────────────────────────────────────────────────────
    // rtspsrc latency=0 is aggressive but suitable for a LAN drone link.
    // Use latency=100 or higher over WAN if frames stutter.
    case Scheme::Rtsp:
        return "decodebin name=dec ! videoconvert name=mid_out";
    // ── UDP: H.264 or H.265 in RTP, or an MPEG transport stream ──────────────
    // Standard ArduPilot / PX4 companion-video stream (default port 5600).
    // URL format: udp://0.0.0.0:5600
    case Scheme::Udp:
        if (o.payload != (int)VideoPayload::Rtp) {
            // The stream names its codec, so decodebin picks the decoder, as for
            // RTSP. The caps after tsdemux take the picture and leave any sound
            // or KLV metadata alone.
            const char* const unwrap = o.payload == (int)VideoPayload::RtpMpegTs
                ? "capsfilter name=mid_in caps=\"application/x-rtp,media=video,clock-rate=90000,encoding-name=MP2T,payload=33\" ! rtpmp2tdepay"
                : "capsfilter name=mid_in caps=\"video/mpegts,systemstream=true\"";
            return std::string(unwrap) +
                   " ! tsdemux ! video/x-h264;video/x-h265;video/mpeg ! decodebin name=dec ! videoconvert name=mid_out";
        }
        return std::string("capsfilter name=mid_in caps=\"application/x-rtp,media=video,clock-rate=90000,encoding-name=") +
               (h265 ? "H265" : "H264") + ",payload=96\""
               " ! rtp" + codec + "depay ! " + codec + "parse ! " + decoder + " ! videoconvert name=mid_out";
    case Scheme::None:
        break;
    }
    return {};
}

static std::string pipeline_desc(Scheme scheme, const VideoOptions& o)
{
    if (scheme == Scheme::Udp && o.payload == (int)VideoPayload::Auto)
        return std::string("udpsrc name=src  capsfilter name=tail caps=") + kSink;
    return (scheme == Scheme::Rtsp ? "rtspsrc name=src latency=0 ! " : "udpsrc name=src ! ") +
           middle_desc(scheme, o) + " ! " + kSink;
}

// ── Decoder and output options ────────────────────────────────────────────────

VideoOptions video_options_clamped(VideoOptions o)
{
    o.payload        = std::clamp(o.payload, (int)VideoPayload::Rtp, (int)VideoPayload::Auto);
    o.codec          = std::clamp(o.codec, (int)VideoCodec::H264, (int)VideoCodec::H265);
    o.decoder        = std::clamp(o.decoder, (int)VideoDecoder::Software, (int)VideoDecoder::Device);
    if (o.decoder == (int)VideoDecoder::Device && o.device.empty()) o.decoder = (int)VideoDecoder::Auto;
    o.decode_threads = std::clamp(o.decode_threads, (int)VideoDecodeThreads::Single,
                                  (int)VideoDecodeThreads::Frame);
    return o;
}

// The decoder settings. A GPU's decoder is only told not to hold frames back
// (NVDEC's max-display-delay is "auto" otherwise); libav's gets the operator's.
static void apply_decoder_options(GstElement* e, const VideoOptions& o)
{
    GstElementFactory* f = gst_element_get_factory(e);
    const char* name = f ? gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(f)) : nullptr;
    if (!name) return;
    GObjectClass* klass = G_OBJECT_GET_CLASS(e);

    // Which decoder runs is otherwise invisible: Auto picks one, and a chosen
    // device that will not take the stream gives way to the next.
    {
        const char* kl = gst_element_factory_get_metadata(f, GST_ELEMENT_METADATA_KLASS);
        if (kl && std::strstr(kl, "Decoder") && std::strstr(kl, "Video"))
            gcs_log("video: decoding with %s", name);
    }

    if (std::strncmp(name, "avdec_", 6) != 0) {
        const char* kl = gst_element_factory_get_metadata(f, GST_ELEMENT_METADATA_KLASS);
        if (kl && std::strstr(kl, "Decoder") && g_object_class_find_property(klass, "max-display-delay"))
            g_object_set(e, "max-display-delay", 0, nullptr);
        return;
    }

    // A stream's sound gets a libav decoder too, from decodebin, with none of these.
    if (!g_object_class_find_property(klass, "max-threads")) return;

    switch ((VideoDecodeThreads)o.decode_threads) {
    case VideoDecodeThreads::Single:
        g_object_set(e, "max-threads", 1, nullptr);
        break;
    case VideoDecodeThreads::Slice:
        g_object_set(e, "max-threads", 0, nullptr);
        if (g_object_class_find_property(klass, "thread-type"))
            gst_util_set_object_arg(G_OBJECT(e), "thread-type", "slice");
        break;
    case VideoDecodeThreads::Frame:
        g_object_set(e, "max-threads", 0, nullptr);
        if (g_object_class_find_property(klass, "thread-type"))
            gst_util_set_object_arg(G_OBJECT(e), "thread-type", "frame");
        break;
    }
    if (g_object_class_find_property(klass, "output-corrupt"))
        g_object_set(e, "output-corrupt", (gboolean)o.show_corrupt, nullptr);
}

// decodebin makes its decoder only once it has seen the stream, long after the
// pipeline is built, so the settings go on as each element joins.
static void on_deep_element_added(GstBin*, GstBin*, GstElement* e, VideoPlayer* vp)
{
    apply_decoder_options(e, vp->opts);
}

// ── Decode devices ────────────────────────────────────────────────────────────

static bool is_hw_decoder(GstElementFactory* f)
{
    const char* k = gst_element_factory_get_metadata(f, GST_ELEMENT_METADATA_KLASS);
    return k && std::strstr(k, "Decoder") && std::strstr(k, "Video") && std::strstr(k, "Hardware");
}

// Whether it can put out frames in ordinary memory, which videoconvert needs.
static bool outputs_system_memory(GstElementFactory* f)
{
    for (const GList* l = gst_element_factory_get_static_pad_templates(f); l; l = l->next) {
        const auto* t = static_cast<const GstStaticPadTemplate*>(l->data);
        if (t->direction != GST_PAD_SRC) continue;
        GstCaps* caps = gst_static_pad_template_get_caps(const_cast<GstStaticPadTemplate*>(t));
        bool ok = gst_caps_is_any(caps);
        for (guint i = 0; !ok && i < gst_caps_get_size(caps); ++i) {
            const GstCapsFeatures* feat = gst_caps_get_features(caps, i);
            ok = gst_structure_has_name(gst_caps_get_structure(caps, i), "video/x-raw") &&
                 (!feat || gst_caps_features_is_equal(feat, GST_CAPS_FEATURES_MEMORY_SYSTEM_MEMORY));
        }
        gst_caps_unref(caps);
        if (ok) return true;
    }
    return false;
}

static std::string device_label(GstElementFactory* f)
{
    std::string label = gst_element_factory_get_metadata(f, GST_ELEMENT_METADATA_LONGNAME);
    // The codec is the same for all of them, and not what tells them apart.
    for (const char* codec : { " H.264", "H.264 " })
        for (size_t p; (p = label.find(codec)) != std::string::npos;) label.erase(p, std::strlen(codec));
    // NVDEC's name does not say which GPU: its CUDA device does.
    if (GstElement* e = gst_element_factory_create(f, nullptr)) {
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(e), "cuda-device-id")) {
            guint id = 0;
            g_object_get(e, "cuda-device-id", &id, nullptr);
            label += " \xc2\xb7 CUDA device " + std::to_string(id);
        }
        gst_object_unref(gst_object_ref_sink(e));
    }
    return label;
}

const std::vector<VideoDecodeDevice>& video_decode_devices()
{
    static std::vector<VideoDecodeDevice> s_devices;
    static bool s_found = false;
    if (s_found) return s_devices;
    s_found = true;

    GstCaps* h264 = gst_caps_from_string("video/x-h264");
    GList* all = gst_element_factory_list_get_elements(GST_ELEMENT_FACTORY_TYPE_DECODER |
                                                       GST_ELEMENT_FACTORY_TYPE_MEDIA_VIDEO,
                                                       GST_RANK_NONE);
    all = g_list_sort(all, gst_plugin_feature_rank_compare_func);
    for (GList* l = all; l; l = l->next) {
        auto* f = GST_ELEMENT_FACTORY(l->data);
        if (!is_hw_decoder(f) || !gst_element_factory_can_sink_any_caps(f, h264) ||
            !outputs_system_memory(f))
            continue;
        s_devices.push_back({ gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(f)), device_label(f) });
    }
    gst_plugin_feature_list_free(all);
    gst_caps_unref(h264);
    return s_devices;
}

// The chosen device's decoder for these caps: its H.264 one, or its H.265
// sibling by name (nvh264dec, nvh265dec), or none if neither takes them.
static GstElementFactory* device_factory_for(const std::string& id, GstCaps* caps)
{
    std::vector<std::string> names{ id };
    if (const size_t p = id.find("h264"); p != std::string::npos)
        names.push_back(std::string(id).replace(p, 4, "h265"));
    for (const std::string& n : names) {
        GstElementFactory* f = gst_element_factory_find(n.c_str());
        if (!f) continue;
        if (gst_element_factory_can_sink_any_caps(f, caps)) return f;
        gst_object_unref(f);
    }
    return nullptr;
}

// decodebin's own choice of what to try for these caps, in its order, with the
// chosen device's decoder moved ahead of every other decoder, and every parser
// ahead of it. Parsers first because a GPU decoder takes only parsed input: it
// wants the profile, which only the parser fills in. By rank alone h265parse
// comes after avdec_h265, which would take the unparsed stream first. The
// other decoders stay behind it, so a device that refuses the stream or fails
// to start falls back to Auto. When the device has nothing for these caps, decodebin's own list as
// its default handler makes it: a handler's answer is final, and null would
// tell decodebin the stream needs nothing more done to it.
static GValueArray* on_autoplug_factories(GstElement*, GstPad*, GstCaps* caps, VideoPlayer* vp)
{
    GstElementFactory* chosen = device_factory_for(vp->opts.device, caps);

    GList* all  = gst_element_factory_list_get_elements(GST_ELEMENT_FACTORY_TYPE_DECODABLE,
                                                        GST_RANK_MARGINAL);
    GList* take = gst_element_factory_list_filter(all, caps, GST_PAD_SINK, gst_caps_is_fixed(caps));
    take = g_list_sort(take, gst_plugin_feature_rank_compare_func);

    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    GValueArray* out = g_value_array_new(g_list_length(take) + 1);
    const auto append = [&](GstElementFactory* f) {
        GValue v = G_VALUE_INIT;
        g_value_init(&v, G_TYPE_OBJECT);
        g_value_set_object(&v, f);
        g_value_array_append(out, &v);
        g_value_unset(&v);
    };
    if (chosen) {
        for (GList* l = take; l; l = l->next)
            if (gst_element_factory_list_is_type(GST_ELEMENT_FACTORY(l->data), GST_ELEMENT_FACTORY_TYPE_PARSER))
                append(GST_ELEMENT_FACTORY(l->data));
        append(chosen);
    }
    for (GList* l = take; l; l = l->next) {
        auto* f = GST_ELEMENT_FACTORY(l->data);
        if (chosen && (f == chosen || gst_element_factory_list_is_type(f, GST_ELEMENT_FACTORY_TYPE_PARSER)))
            continue;
        append(f);
    }
    G_GNUC_END_IGNORE_DEPRECATIONS

    gst_plugin_feature_list_free(take);
    gst_plugin_feature_list_free(all);
    if (chosen) gst_object_unref(chosen);
    return out;
}

// ── Reconnecting ──────────────────────────────────────────────────────────────

// No frame for this long while playing: the sender has gone quiet without
// saying so, which is how a UDP feed ends and how an RTSP one often does.
static constexpr int64_t STALL_US = 5 * G_USEC_PER_SEC;

// RTSP with no picture this long after starting has hung somewhere in the
// handshake. UDP is not timed: it only listens, and waits for a sender.
static constexpr int64_t RTSP_CONNECT_US = 15 * G_USEC_PER_SEC;

// A recognised UDP feed with no picture for this long: the sender may have
// changed to something else, or been misread. Longer than any sane gap between
// keyframes.
static constexpr int64_t FOUND_NO_PICTURE_US = 30 * G_USEC_PER_SEC;

// How often to say that a UDP feed still being recognised is silent.
static constexpr int64_t SAY_QUIET_US = 5 * G_USEC_PER_SEC;

static int64_t backoff_us(int failures)
{
    static constexpr int STEPS_S[] = { 1, 2, 4, 8, 10 };
    const int i = failures < 1 ? 0 : (failures > 5 ? 4 : failures - 1);
    return (int64_t)STEPS_S[i] * G_USEC_PER_SEC;
}

// The pipeline gone and the last frame with it; `want`, the URL and the error
// are left as they are.
static void teardown(VideoPlayer& vp)
{
    if (vp.pipeline) {
        // The source's thread may be adding the rest of the pipeline at this
        // moment (on_udp_packet): let it finish, and have it add nothing after.
        {
            std::lock_guard<std::mutex> lk(vp.graph_mtx);
            vp.closing = true;
        }
        gst_element_set_state(vp.pipeline, GST_STATE_NULL);
        gst_object_unref(vp.pipeline);
        vp.pipeline = nullptr;
    }
    if (vp.appsink) {
        gst_object_unref(vp.appsink);
        vp.appsink = nullptr;
    }
    vp.detect.store(VideoPlayer::NotUsed, std::memory_order_release);
    std::lock_guard<std::mutex> lk(vp.frame_mtx);
    vp.frame_data.clear();
    vp.frame_w   = 0;
    vp.frame_h   = 0;
    vp.new_frame = false;
}

// Something went wrong with the feed: try again later if it is still wanted,
// otherwise stop at Error. `why` is printf-style into error_msg.
static void fail(VideoPlayer& vp, const char* why)
{
    if (why != vp.error_msg)
        std::snprintf(vp.error_msg, sizeof(vp.error_msg), "%s", why);
    teardown(vp);
    if (vp.want) {
        ++vp.failures;
        vp.retry_at_us = g_get_monotonic_time() + backoff_us(vp.failures);
        vp.state.store(VideoState::Waiting, std::memory_order_release);
    } else {
        vp.state.store(VideoState::Error, std::memory_order_release);
    }
}

// Software only, where decodebin chooses: it would take a GPU's decoder first.
// One device first, where one was chosen.
static void set_up_decodebin(VideoPlayer& vp, GstElement* bin)
{
    GstElement* dec = gst_bin_get_by_name(GST_BIN(bin), "dec");
    if (!dec) return;
    if (vp.opts.decoder == (int)VideoDecoder::Software &&
        g_object_class_find_property(G_OBJECT_GET_CLASS(dec), "force-sw-decoders"))
        g_object_set(dec, "force-sw-decoders", TRUE, nullptr);
    if (vp.opts.decoder == (int)VideoDecoder::Device)
        g_signal_connect(dec, "autoplug-factories", G_CALLBACK(on_autoplug_factories), &vp);
    gst_object_unref(dec);
}

// ── Recognising a UDP feed ────────────────────────────────────────────────────
//
// With the payload on Auto the pipeline starts as a source and a sink with
// nothing between them. Packets are looked at and dropped here until they give
// the format away; then the rest is put in and the packet that did it goes on
// through, all on the source's own thread. Starting again with the right
// pipeline would be simpler, and would lose the keyframe that packet begins.

static bool add_middle(VideoPlayer& vp, GstElement* src)
{
    const std::string desc = middle_desc(Scheme::Udp, vp.found);
    gcs_log("video: pipeline: udpsrc ! %s ! %s", desc.c_str(), kSink);
    GError*     err = nullptr;
    GstElement* mid = gst_parse_bin_from_description(desc.c_str(), FALSE, &err);
    if (!mid || err) {
        GST_ELEMENT_ERROR(src, CORE, MISSING_PLUGIN, ("%s", err ? err->message : "no decoder pipeline"), (nullptr));
        if (err) g_error_free(err);
        if (mid) gst_object_unref(gst_object_ref_sink(mid));
        return false;
    }
    // Its two ends, by name. Left to find them itself, the parser would take the
    // sink of a decodebin that tsdemux has yet to be linked to for the way in.
    for (const auto& [el_name, pad_name] : { std::pair{ "mid_in", "sink" }, std::pair{ "mid_out", "src" } }) {
        GstElement* el  = gst_bin_get_by_name(GST_BIN(mid), el_name);
        GstPad*     pad = gst_element_get_static_pad(el, pad_name);
        gst_element_add_pad(mid, gst_ghost_pad_new(pad_name, pad));
        gst_object_unref(pad);
        gst_object_unref(el);
    }
    // The decoder's own options go on as the bin joins the pipeline, through
    // on_deep_element_added.
    set_up_decodebin(vp, mid);

    GstElement* tail = gst_bin_get_by_name(GST_BIN(vp.pipeline), "tail");
    gst_bin_add(GST_BIN(vp.pipeline), mid);
    // From the sink back, so that nothing is pushed at what is not ready for it.
    const bool ok = tail && gst_element_link(mid, tail) && gst_element_sync_state_with_parent(mid) &&
                    gst_element_link(src, mid);
    if (tail) gst_object_unref(tail);
    if (!ok) GST_ELEMENT_ERROR(src, CORE, PAD, ("The decoder could not be put in the pipeline"), (nullptr));
    return ok;
}

static GstPadProbeReturn on_udp_packet(GstPad* pad, GstPadProbeInfo* info, gpointer data)
{
    auto& vp = *static_cast<VideoPlayer*>(data);

    // Found already, and the rest could not be added: nothing to do but wait for
    // poll to take the pipeline down.
    if (vp.detect.load(std::memory_order_relaxed) == VideoPlayer::Found) return GST_PAD_PROBE_DROP;

    const auto settled_by = [&](GstBuffer* buf) {
        GstMapInfo map;
        if (!gst_buffer_map(buf, &map, GST_MAP_READ)) return false;
        vp.udp_packets.fetch_add(1, std::memory_order_relaxed);
        const bool yes = video_detect_packet(vp.looking, map.data, map.size, vp.found);
        gst_buffer_unmap(buf, &map);
        return yes;
    };
    bool settled = false;
    if (info->type & GST_PAD_PROBE_TYPE_BUFFER_LIST) {
        GstBufferList* list = gst_pad_probe_info_get_buffer_list(info);
        for (guint i = 0; !settled && i < gst_buffer_list_length(list); ++i)
            settled = settled_by(gst_buffer_list_get(list, i));
    } else {
        settled = settled_by(gst_pad_probe_info_get_buffer(info));
    }
    if (!settled) return GST_PAD_PROBE_DROP;

    std::lock_guard<std::mutex> lk(vp.graph_mtx);
    if (vp.closing) return GST_PAD_PROBE_DROP;
    vp.found_us.store(g_get_monotonic_time(), std::memory_order_relaxed);
    vp.detect.store(VideoPlayer::Found, std::memory_order_release);
    GstElement* src = gst_pad_get_parent_element(pad);
    if (!src) return GST_PAD_PROBE_DROP;
    const bool ok = add_middle(vp, src);
    gst_object_unref(src);
    // On failure the error is on the bus, for poll to act on.
    return ok ? GST_PAD_PROBE_REMOVE : GST_PAD_PROBE_DROP;
}

// Build and play the pipeline for vp.url. On failure, fail() has been called.
static void build(VideoPlayer& vp)
{
    teardown(vp);
    vp.state.store(VideoState::Connecting, std::memory_order_release);
    vp.started_us = g_get_monotonic_time();
    vp.last_frame_us.store(0, std::memory_order_relaxed);
    vp.clean_seen    = false;
    vp.held_since_us = 0;

    const Scheme scheme = url_scheme(vp.url);
    if (scheme == Scheme::None) {
        // Not worth retrying: it will not get any better on its own.
        vp.want = false;
        fail(vp, "Unsupported scheme \xe2\x80\x94 use rtsp:// or udp://");
        return;
    }
    if (!url_clean(vp.url)) {
        vp.want = false;
        fail(vp, "The URL has spaces or control characters in it");
        return;
    }
    std::string udp_host;
    int         udp_port = 0;
    if (scheme == Scheme::Udp && !parse_udp(vp.url, udp_host, udp_port)) {
        vp.want = false;
        fail(vp, "Expected udp://host:port, e.g. udp://0.0.0.0:5600");
        return;
    }

    GError* err = nullptr;
    vp.opts     = video_options_clamped(vp.opts);
    vp.pipeline = gst_parse_launch(pipeline_desc(scheme, vp.opts).c_str(), &err);
    if (!vp.pipeline || err) {
        char msg[256];
        std::snprintf(msg, sizeof(msg), "%s", err ? err->message : "gst_parse_launch failed");
        if (err) g_error_free(err);
        // A missing plugin, most likely: retrying will not install it.
        vp.want = false;
        fail(vp, msg);
        return;
    }

    GstElement* src = gst_bin_get_by_name(GST_BIN(vp.pipeline), "src");
    vp.appsink      = gst_bin_get_by_name(GST_BIN(vp.pipeline), "videosink");
    if (!src || !vp.appsink) {
        if (src) gst_object_unref(src);
        vp.want = false;
        fail(vp, "internal: pipeline elements not found");
        return;
    }
    if (scheme == Scheme::Rtsp)
        g_object_set(src, "location", vp.url, nullptr);
    else
        g_object_set(src, "address", udp_host.c_str(), "port", udp_port, nullptr);
    if (scheme == Scheme::Udp && vp.opts.payload == (int)VideoPayload::Auto) {
        gcs_log("video detect: listening on %s port %d, format not known yet; waiting for packets",
                udp_host.c_str(), udp_port);
        vp.looking       = VideoDetect{};
        vp.closing       = false;   // no other thread yet
        vp.found         = vp.opts;
        vp.quiet_said_us = vp.started_us;
        vp.udp_packets.store(0, std::memory_order_relaxed);
        vp.detect.store(VideoPlayer::Looking, std::memory_order_release);
        GstPad* pad = gst_element_get_static_pad(src, "src");
        gst_pad_add_probe(pad, (GstPadProbeType)(GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_BUFFER_LIST),
                          on_udp_packet, &vp, nullptr);
        gst_object_unref(pad);
    } else if (scheme == Scheme::Udp) {
        gcs_log("video: listening on %s port %d for %s, as set in DECODER SETTINGS; not detecting",
                udp_host.c_str(), udp_port, video_format_name(vp.opts));
    }
    gst_object_unref(src);

    set_up_decodebin(vp, vp.pipeline);

    // Decoder: set now if it is already there (UDP), and as it arrives (decodebin).
    if (GstElement* dec = gst_bin_get_by_name(GST_BIN(vp.pipeline), "vdec")) {
        apply_decoder_options(dec, vp.opts);
        gst_object_unref(dec);
    }
    g_signal_connect(vp.pipeline, "deep-element-added", G_CALLBACK(on_deep_element_added), &vp);

    // Output: as decoded, or paced to the timestamps, and then whether late
    // frames are dropped (QoS, which also has the decoder skip ahead).
    g_object_set(vp.appsink,
                 "sync", (gboolean)vp.opts.sync,
                 "qos",  (gboolean)(vp.opts.sync && vp.opts.drop_late),
                 nullptr);

    g_object_set(vp.appsink, "emit-signals", TRUE, nullptr);
    g_signal_connect(vp.appsink, "new-sample",
                     G_CALLBACK(on_new_sample), &vp);

    if (gst_element_set_state(vp.pipeline, GST_STATE_PLAYING)
            == GST_STATE_CHANGE_FAILURE)
        fail(vp, "Failed to set pipeline to PLAYING");
}

// ── Public API ────────────────────────────────────────────────────────────────

void video_player_start(VideoPlayer& vp)
{
    vp.error_msg[0] = '\0';
    vp.want         = true;
    vp.failures     = 0;
    build(vp);
}

void video_player_stop(VideoPlayer& vp)
{
    vp.want     = false;
    vp.failures = 0;
    teardown(vp);
    vp.state.store(VideoState::Idle, std::memory_order_release);
}

int video_player_retry_in_s(const VideoPlayer& vp)
{
    if (vp.state.load(std::memory_order_acquire) != VideoState::Waiting) return 0;
    const int64_t left = vp.retry_at_us - g_get_monotonic_time();
    return left <= 0 ? 0 : (int)((left + G_USEC_PER_SEC - 1) / G_USEC_PER_SEC);
}

void video_player_poll(VideoPlayer& vp)
{
    const int64_t now = g_get_monotonic_time();

    if (vp.state.load(std::memory_order_acquire) == VideoState::Waiting) {
        if (vp.want && now >= vp.retry_at_us) build(vp);
        return;
    }
    if (!vp.pipeline) return;

    GstBus* bus = gst_element_get_bus(vp.pipeline);
    if (!bus) return;

    GstMessage* msg;
    while (vp.pipeline &&
           (msg = gst_bus_pop_filtered(bus,
                      static_cast<GstMessageType>(
                          GST_MESSAGE_ERROR | GST_MESSAGE_EOS))))
    {
        switch (GST_MESSAGE_TYPE(msg)) {
        case GST_MESSAGE_ERROR: {
            GError* gerr  = nullptr;
            gchar*  debug = nullptr;
            gst_message_parse_error(msg, &gerr, &debug);
            std::snprintf(vp.error_msg, sizeof(vp.error_msg),
                          "%s", gerr ? gerr->message : "unknown error");
            if (gerr)  g_error_free(gerr);
            if (debug) g_free(debug);
            gst_message_unref(msg);
            gst_object_unref(bus);
            fail(vp, vp.error_msg);
            return;
        }
        case GST_MESSAGE_EOS:
            gst_message_unref(msg);
            gst_object_unref(bus);
            fail(vp, "stream ended (EOS)");
            return;
        default:
            break;
        }
        gst_message_unref(msg);
    }
    gst_object_unref(bus);

    // A picture that has stopped, or an RTSP handshake that never finished.
    const VideoState st = vp.state.load(std::memory_order_acquire);
    if (st == VideoState::Playing) {
        vp.failures    = 0;   // it worked: the next failure starts the pauses over
        vp.error_msg[0] = '\0';
        const int64_t last = vp.last_frame_us.load(std::memory_order_relaxed);
        if (last && now - last > STALL_US)
            fail(vp, "no picture for 5 s");
    } else if (st == VideoState::Connecting && url_scheme(vp.url) == Scheme::Rtsp &&
               now - vp.started_us > RTSP_CONNECT_US) {
        fail(vp, "no picture 15 s after connecting");
    } else if (st == VideoState::Connecting) {
        const int detect = vp.detect.load(std::memory_order_acquire);
        if (detect == VideoPlayer::Looking && !vp.udp_packets.load(std::memory_order_relaxed) &&
            now - vp.quiet_said_us > SAY_QUIET_US) {
            vp.quiet_said_us = now;
            gcs_log("video detect: nothing received on %s after %d s. Is the sender using this port, and is "
                    "no other program listening on it?", vp.url, (int)((now - vp.started_us) / G_USEC_PER_SEC));
        } else if (detect == VideoPlayer::Found &&
                   now - vp.found_us.load(std::memory_order_relaxed) > FOUND_NO_PICTURE_US) {
            gcs_log("video detect: no picture 30 s after finding %s; starting over", video_format_name(vp.found));
            fail(vp, "no picture 30 s after the format was found");
        }
    }
}
