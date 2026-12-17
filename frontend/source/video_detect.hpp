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

#include <cstddef>
#include <cstdint>

#include "frontend/source/video_options.hpp"

// ── Finding out what a UDP feed is ────────────────────────────────────────────
//
// Nothing in a UDP feed says what it is, but its packets give it away. In order:
//   1. The wrapping: an MPEG transport stream has 0x47 every 188 bytes, RTP has
//      version 2 in its first two bits.
//   2. What the RTP holds: a transport stream, by payload type 33 or the same
//      188-byte pattern, or else a codec.
//   3. The codec: by its parameter sets, whose headers cannot be mistaken for
//      the other's and which come with each keyframe. Failing those, by what
//      most of a good many packets look like.
// Every step is logged. Looks only at bytes; GStreamer is video_player.cpp's.
struct VideoDetect {
    int  packets    = 0;       // seen, of any kind
    int  rtp        = 0;       // of those, RTP that could hold a codec
    int  like_h264  = 0;       // of those, with a header only one codec would use
    int  like_h265  = 0;
    int  strangers  = 0;       // neither RTP nor MPEG-TS
    int  last_pt    = -1;      // RTP payload type last logged
};

// One packet, as it came. True once the format is known, with `found`'s payload,
// and its codec where that is for the operator to say, set to it; the packet that
// settles it is the first one worth decoding.
bool video_detect_packet(VideoDetect& d, const uint8_t* data, size_t size, VideoOptions& found);

// "H.264 in RTP", "MPEG-TS"... for options whose payload is not Auto.
const char* video_format_name(const VideoOptions& o);
