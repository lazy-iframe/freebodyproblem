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

// frontend/source/video_options.hpp
//
// The feed's decoder and output options, apart from video_player.hpp so that
// settings can hold them without bringing in GStreamer.

#pragma once

#include <string>
#include <vector>

// ── Decoder and output options ────────────────────────────────────────────────
//
// How the picture is decoded and handed to the screen, chosen by the operator
// under the URL and applied when the feed is next started. Only this end: how
// the camera encodes (x264's zerolatency tune, the keyframe interval, the
// bitrate) is set on the sender and cannot be changed from here. Saved in
// settings by number, so the numbering is fixed.

enum class VideoDecodeThreads : int {
    Single = 0,   // one thread: the least delay, and what was always used
    Slice  = 1,   // several, each on part of a frame: no added delay, but only
                  // helps if the encoder cut its frames into slices
    Frame  = 2,   // several, each on a frame of its own: the most throughput,
                  // for 4K or a weak CPU, at a frame of delay per thread
};

// Which decoder. Software is libav's, on the CPU, the one the thread and
// damaged-frame options apply to. Auto takes the best the machine has, a GPU's
// (NVDEC, VA-API, VideoToolbox) where there is one, set for the least delay.
// Device is one GPU decoder in particular, VideoOptions::device; should it not
// take the stream, or not start, the rest are tried in Auto's order.
enum class VideoDecoder : int { Software = 0, Auto = 1, Device = 2 };

// What a UDP feed in plain RTP carries. RTP does not say, so the operator does; RTSP
// does, and this is not used for it.
enum class VideoCodec : int { H264 = 0, H265 = 1 };

// How a UDP feed is wrapped: the codec straight in RTP, or an MPEG transport
// stream, either bare in the datagrams or itself in RTP (RFC 2250). A transport
// stream says which codec it carries, so VideoCodec is only for Rtp.
// Auto works out which from the packets, codec included (video_detect.hpp).
enum class VideoPayload : int { Rtp = 0, MpegTs = 1, RtpMpegTs = 2, Auto = 3 };

struct VideoOptions {
    // ── UDP feeds
    int  payload        = (int)VideoPayload::Auto;
    // ── Decoder
    int  codec          = (int)VideoCodec::H264;
    int  decoder        = (int)VideoDecoder::Software;
    std::string device;   // with Device: a VideoDecodeDevice's id
    // These two only for the software decoder.
    int  decode_threads = (int)VideoDecodeThreads::Single;
    // After a lost packet, show the smeared frames the decoder makes of it, or
    // hold the last good picture until the next keyframe.
    bool show_corrupt   = true;

    // ── Output
    // Show each frame at its timestamp rather than the moment it is decoded:
    // steadier motion on a jittery link, at the cost of some delay.
    bool sync      = false;
    // While pacing, drop frames already too late to show, and tell the decoder
    // to skip ahead, rather than falling further behind. Only with sync.
    bool drop_late = true;

    bool operator==(const VideoOptions& o) const
    {
        return payload == o.payload && codec == o.codec && decoder == o.decoder && device == o.device && decode_threads == o.decode_threads && show_corrupt == o.show_corrupt &&
               sync == o.sync && drop_late == o.drop_late;
    }
    bool operator!=(const VideoOptions& o) const { return !(*this == o); }
};

// Every field brought into range, so a hand-edited settings file cannot put
// anything unexpected into a pipeline.
VideoOptions video_options_clamped(VideoOptions o);

// ── Decode devices ────────────────────────────────────────────────────────────

// A GPU's H.264 decoder that can hand frames to the feed, as GStreamer has it
// registered on this machine: one per GPU and API (NVDEC on CUDA device 1,
// VA-API on renderD129...). Decoders that only output GPU memory the feed
// cannot read, such as Vulkan's, are left out.
struct VideoDecodeDevice {
    std::string id;      // its H.264 decoder's element name, e.g. nvh264dec
    std::string label;   // for the operator, e.g. "NVDEC · CUDA device 0"
};

// Found once, on first call, and kept. UI thread. Implemented in
// video_player.cpp, with the rest of what touches GStreamer.
const std::vector<VideoDecodeDevice>& video_decode_devices();
