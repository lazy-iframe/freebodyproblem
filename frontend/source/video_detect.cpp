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

#include "frontend/source/video_detect.hpp"
#include "frontend/source/app_log.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

// Enough packets that look like one codec to go by, without parameter sets.
static constexpr int LOOKS_ENOUGH = 100;

// How often to say that it is still looking, in packets.
static constexpr int SAY_EVERY = 250;

static std::string hex_start(const uint8_t* p, size_t n)
{
    std::string s;
    char b[4];
    for (size_t i = 0; i < std::min<size_t>(n, 12); ++i) {
        std::snprintf(b, sizeof(b), i ? " %02x" : "%02x", p[i]);
        s += b;
    }
    return s;
}

// Whole 188-byte packets, each starting with the sync byte.
static bool is_mpegts(const uint8_t* p, size_t n)
{
    if (n < 188 || n % 188 != 0) return false;
    for (size_t i = 0; i < n; i += 188)
        if (p[i] != 0x47) return false;
    return true;
}

// The payload of an RTP packet, past its CSRCs and header extension and without
// its padding.
static bool rtp_payload(const uint8_t* p, size_t n, const uint8_t*& out, size_t& out_n)
{
    if (n < 12 || (p[0] >> 6) != 2) return false;
    size_t at = 12 + (size_t)(p[0] & 0x0F) * 4;
    if (p[0] & 0x10) {
        if (at + 4 > n) return false;
        at += 4 + ((size_t)p[at + 2] << 8 | p[at + 3]) * 4;
    }
    const size_t pad = (p[0] & 0x20) ? p[n - 1] : 0;
    if (at + pad >= n) return false;
    out   = p + at;
    out_n = n - at - pad;
    return true;
}

// ── Codec evidence ────────────────────────────────────────────────────────────
//
// An H.264 header is one byte: a zero bit, two of importance, five of type. An
// H.265 one is two: a zero bit, six of type, six of layer (0), three of temporal
// id (never 0). So H.265's first byte is always even in a single-layer stream,
// and an H.264 SPS or slice, types 7, 1 and 5, is always odd.

static bool h264_sps(const uint8_t* p, size_t n)
{
    if (n < 4 || (p[0] & 0x80) || (p[0] & 0x1F) != 7 || !(p[0] & 0x60)) return false;
    static constexpr uint8_t PROFILES[] = { 44, 66, 77, 83, 86, 88, 100, 110, 118, 122, 128, 134, 138, 139, 244 };
    return std::find(std::begin(PROFILES), std::end(PROFILES), p[1]) != std::end(PROFILES);
}

// VPS or SPS. Read as H.264 these are types 0 and 2, which RTP has no use for.
static bool h265_params(const uint8_t* p, size_t n)
{
    return n >= 4 && (p[0] == 0x40 || p[0] == 0x42) && p[1] == 0x01;
}

// The NAL units of an aggregation packet, each behind its 16-bit size.
template <class Fn>
static const uint8_t* find_in_aggregate(const uint8_t* p, size_t n, size_t at, Fn is)
{
    while (at + 2 < n) {
        const size_t len = (size_t)p[at] << 8 | p[at + 1];
        at += 2;
        if (!len || at + len > n) break;
        if (is(p + at, len)) return p + at;
        at += len;
    }
    return nullptr;
}

static const uint8_t* find_h264_sps(const uint8_t* p, size_t n)
{
    if (h264_sps(p, n)) return p;
    return (p[0] & 0x9F) == 24 ? find_in_aggregate(p, n, 1, h264_sps) : nullptr;   // STAP-A
}

static const uint8_t* find_h265_params(const uint8_t* p, size_t n)
{
    if (h265_params(p, n)) return p;
    return n > 2 && p[0] == 0x60 && (p[1] & 0xF8) == 0                             // AP
        ? find_in_aggregate(p, n, 2, h265_params) : nullptr;
}

static bool looks_h264(const uint8_t* p, size_t n)
{
    if (n < 2 || (p[0] & 0x80)) return false;
    const int type = p[0] & 0x1F;
    if (type == 1 || type == 5) return true;
    const int inner = p[1] & 0x1F;                       // FU-A: a slice in pieces
    return type == 28 && (inner == 1 || inner == 5) && (p[1] & 0xC0) != 0xC0;
}

static bool looks_h265(const uint8_t* p, size_t n)
{
    if (n < 3 || (p[0] & 0x81) || (p[1] & 0xF8) || !(p[1] & 0x07)) return false;
    const int type = p[0] >> 1;
    return type <= 1 || type == 19 || type == 21 || type == 49;   // slices, and an FU
}

// ── The steps ─────────────────────────────────────────────────────────────────

const char* video_format_name(const VideoOptions& o)
{
    switch ((VideoPayload)o.payload) {
    case VideoPayload::MpegTs:    return "MPEG-TS";
    case VideoPayload::RtpMpegTs: return "MP2TS in RTP";
    default: return o.codec == (int)VideoCodec::H265 ? "H.265 in RTP" : "H.264 in RTP";
    }
}

static bool settle(const VideoDetect& d, VideoOptions& found, VideoPayload payload, VideoCodec codec)
{
    found.payload = (int)payload;
    if (payload == VideoPayload::Rtp) found.codec = (int)codec;
    gcs_log("video detect: RESULT %s, after %d packet%s", video_format_name(found), d.packets,
            d.packets == 1 ? "" : "s");
    return true;
}

bool video_detect_packet(VideoDetect& d, const uint8_t* data, size_t size, VideoOptions& found)
{
    if (!size) return false;
    if (++d.packets == 1)
        gcs_log("video detect: first packet, %zu bytes: %s ...", size, hex_start(data, size).c_str());

    // 1. The wrapping
    if (is_mpegts(data, size)) {
        gcs_log("video detect: step 1, wrapping: 0x47 sync byte every 188 bytes (%zu in the packet), "
                "so a bare transport stream, which names its own codec", size / 188);
        return settle(d, found, VideoPayload::MpegTs, VideoCodec::H264);
    }
    const uint8_t* p = nullptr;
    size_t         n = 0;
    if (!rtp_payload(data, size, p, n)) {
        // The first few, then now and then: a wrong sender can send thousands.
        if (++d.strangers <= 3 || d.strangers % SAY_EVERY == 0) {
            const bool annexb = size > 4 && !data[0] && !data[1] && (data[2] == 1 || (!data[2] && data[3] == 1));
            gcs_log("video detect: step 1, wrapping: packet %d is neither MPEG-TS nor RTP (%s)%s", d.packets,
                    hex_start(data, size).c_str(),
                    annexb ? "; it looks like H.264 or H.265 with no wrapping, which is not supported" : "");
        }
        return false;
    }
    const int pt = data[1] & 0x7F;
    if (pt >= 72 && pt <= 76) return false;   // RTCP on the same port
    const bool new_pt = pt != d.last_pt;
    d.last_pt = pt;
    if (new_pt)
        gcs_log("video detect: step 1, wrapping: not MPEG-TS; RTP version 2, payload type %d%s", pt,
                pt >= 96 ? " (dynamic: it does not say what is inside)" : "");

    // 2. What is in the RTP
    if (is_mpegts(p, n)) {
        gcs_log("video detect: step 2, contents: 0x47 sync byte every 188 bytes inside the RTP, so a "
                "transport stream, which names its own codec");
        return settle(d, found, VideoPayload::RtpMpegTs, VideoCodec::H264);
    }
    if (pt < 96) {
        if (new_pt)
            gcs_log("video detect: step 2, contents: payload type %d is fixed as %s, which is not supported over UDP; "
                    "ignoring these packets", pt,
                    pt == 26 ? "MJPEG" : pt == 32 ? "MPEG-1/2 video" : pt == 33 ? "MPEG-TS, but has no 0x47 sync bytes"
                                                                               : "something other than H.264 or H.265");
        return false;
    }
    if (++d.rtp == 1)
        gcs_log("video detect: step 2, contents: not a transport stream, so H.264 or H.265 straight in RTP; "
                "looking for the headers sent with a keyframe");

    // 3. The codec
    if (const uint8_t* sps = find_h264_sps(p, n)) {
        gcs_log("video detect: step 3, codec: H.264 SPS in packet %d, profile %d, level %d.%d", d.packets,
                sps[1], sps[3] / 10, sps[3] % 10);
        return settle(d, found, VideoPayload::Rtp, VideoCodec::H264);
    }
    if (const uint8_t* ps = find_h265_params(p, n)) {
        gcs_log("video detect: step 3, codec: H.265 %s in packet %d", ps[0] == 0x40 ? "VPS" : "SPS", d.packets);
        return settle(d, found, VideoPayload::Rtp, VideoCodec::H265);
    }
    if (looks_h264(p, n)) ++d.like_h264;
    if (looks_h265(p, n)) ++d.like_h265;

    // No headers: go by the slices, if they all but agree. Nothing is lost by
    // it, as the decoder then waits for the same keyframe.
    const int most = std::max(d.like_h264, d.like_h265), least = std::min(d.like_h264, d.like_h265);
    if (most >= LOOKS_ENOUGH && least * 20 <= most) {
        const bool h265 = d.like_h265 > d.like_h264;
        gcs_log("video detect: step 3, codec: no headers yet, but %d packets look like H.264 and %d like H.265; "
                "going by those", d.like_h264, d.like_h265);
        return settle(d, found, VideoPayload::Rtp, h265 ? VideoCodec::H265 : VideoCodec::H264);
    }
    if (d.rtp % SAY_EVERY == 0)
        gcs_log("video detect: step 3, codec: still looking after %d packets, %d like H.264 and %d like H.265",
                d.packets, d.like_h264, d.like_h265);
    return false;
}
