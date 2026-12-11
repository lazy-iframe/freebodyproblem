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

#include <cstdint>
#include <string>
#include <string_view>

#include "backend/calibration/positions.hpp"
#include "backend/calibration/px4_sides.hpp"
#include "backend/mavlink/parser/parser.hpp"   // StatusText

// ─────────────────────────────────────────────────────────────────────────────
// Accelerometer calibration — the GCS half of ArduPilot's six-position routine.
//
// The vehicle drives it. After MAV_CMD_PREFLIGHT_CALIBRATION with the
// accelerometer parameter set, it asks for one orientation at a time and waits;
// the GCS answers each with MAV_CMD_ACCELCAL_VEHICLE_POS once the airframe has
// actually been moved. Six positions, then a verdict.
//
// Each request arrives twice, in two forms:
//
//   • STATUSTEXT — "Place vehicle level and press any key." Prose, meant for a
//     person, and what the panel puts on screen.
//   • MAV_CMD_ACCELCAL_VEHICLE_POS — the same request as an enum, and the only
//     form that reports SUCCESS and FAILED as values rather than wording.
//
// This tracks both, because neither alone is enough: the command is
// unambiguous but says nothing a human wants to read, and the text is readable
// but is a sentence that firmware is free to rephrase. The command wins where
// they disagree.
//
// Holds no link and sends nothing — it is fed messages and reports what the
// caller should transmit.
//
// PX4 runs the same six positions differently (commander's
// calibration_routines.cpp). Nothing is confirmed: the vehicle watches its own
// accelerometers, takes whichever pending side it comes to rest on, and says
// so in STATUSTEXTs that all begin "[cal] ". It does not use
// ACCELCAL_VEHICLE_POS at all, so on PX4 the text is the whole protocol:
//
//   [cal] calibration started: 2 accel
//   [cal] pending: back front left right up down     ← sides still to do
//   [cal] down orientation detected                  ← measuring this one
//   [cal] down side done, rotate to a different side
//   [cal] calibration done: accel | failed: <why> | cancelled
//
// Its sides are named for the face pointing down: "down" is level, "up" is
// upside down, "front" nose down, "back" tail down (nose up).
// ─────────────────────────────────────────────────────────────────────────────


class AccelCalibration {
public:
    // Whose six-position routine is being followed. See the note above.
    enum class Protocol { ArduPilot, PX4 };

    // One position as the checklist shows it.
    enum class Side { Pending, Current, Done };

    enum class Phase {
        Idle,        // nothing running
        Starting,    // command sent, waiting for the vehicle's first request
        Waiting,     // the vehicle has asked for a position; move the airframe.
                     // PX4: waiting for it to come to rest on a pending side
        Confirming,  // position reported, waiting for the vehicle to move on
                     // (ArduPilot only)
        Succeeded,
        Failed,
    };

    // A calibration was requested. The caller sends the command; this only
    // starts expecting the traffic that follows.
    void begin(Protocol protocol = Protocol::ArduPilot);

    // Abandon it locally. The caller decides whether to tell the vehicle.
    void cancel();

    // Feed the COMMAND_ACK for PREFLIGHT_CALIBRATION (MAV_RESULT). Only the
    // answer to the start matters: a refusal there — armed, or another
    // calibration already running — means no run is coming, and waiting for
    // one would leave the panel saying "waiting" for good.
    void on_command_ack(uint8_t result);

    // Feed MAV_CMD_ACCELCAL_VEHICLE_POS as it arrives, param1 verbatim.
    // Ignored unless a calibration is running.
    void on_vehicle_pos(uint32_t position);

    // Feed each new STATUSTEXT. Kept as the on-screen instruction when it reads
    // like a position request, and used to infer the position when no command
    // has arrived for it. Ignored unless a calibration is running.
    void on_statustext(const StatusText& st);

    // The operator says the airframe is in the requested position. Returns the
    // value to send as MAV_CMD_ACCELCAL_VEHICLE_POS, or None when there is
    // nothing outstanding to confirm.
    AccelCalPos confirm();

    Phase       phase()     const { return phase_; }
    Protocol    protocol()  const { return protocol_; }
    // ArduPilot: the position asked for. PX4: the side being measured, None
    // between sides.
    AccelCalPos requested() const { return requested_; }

    // Where the index-th position of accel_cal_pos_at() stands.
    Side side(int index) const;

    // The vehicle's own words for the current step, empty until it has spoken.
    // Shown verbatim: it is the vehicle that knows what it wants, and
    // paraphrasing it here would only add a second thing to keep in step.
    const std::string& message() const { return message_; }

    // Positions confirmed so far, 0-6. On PX4, the sides the vehicle has
    // finished, in whatever order it took them.
    int confirmed_count() const;

    bool running() const { return phase_ == Phase::Starting ||
                                  phase_ == Phase::Waiting  ||
                                  phase_ == Phase::Confirming; }

    // Reads `text` as a position request. Exposed for the fallback path and
    // because the wording is the fragile part worth testing on its own.
    // Returns None when the line is not one.
    static AccelCalPos parse_statustext(const char* text);

private:
    Protocol    protocol_  = Protocol::ArduPilot;
    Phase       phase_     = Phase::Idle;
    AccelCalPos requested_ = AccelCalPos::None;
    AccelCalPos last_done_ = AccelCalPos::None;
    std::string message_;
    int         confirmed_ = 0;
    Px4SideTracker sides_;          // PX4 only

    void set_requested(AccelCalPos pos);
    void on_px4_statustext(std::string_view body);
};
