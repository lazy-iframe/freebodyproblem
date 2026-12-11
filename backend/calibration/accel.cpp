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


#include "backend/calibration/accel.hpp"
#include "lib/mav_result.hpp"
#include "lib/text.hpp"

#include <cctype>
#include <cstring>

namespace {

// The six, in the order ArduPilot walks them.
const AccelCalPos kOrder[] = {
    AccelCalPos::Level,
    AccelCalPos::Left,
    AccelCalPos::Right,
    AccelCalPos::NoseDown,
    AccelCalPos::NoseUp,
    AccelCalPos::Back,
};
constexpr int kOrderCount = (int)(sizeof(kOrder) / sizeof(kOrder[0]));

} // namespace

// ── Position labels ──────────────────────────────────────────────────────────

const char* accel_cal_pos_label(AccelCalPos pos)
{
    switch (pos) {
    case AccelCalPos::Level:    return "LEVEL";
    case AccelCalPos::Left:     return "LEFT SIDE";
    case AccelCalPos::Right:    return "RIGHT SIDE";
    case AccelCalPos::NoseDown: return "NOSE DOWN";
    case AccelCalPos::NoseUp:   return "NOSE UP";
    case AccelCalPos::Back:     return "ON ITS BACK";
    default:                    return nullptr;
    }
}

int accel_cal_pos_count() { return kOrderCount; }

AccelCalPos accel_cal_pos_at(int index)
{
    if (index < 0 || index >= kOrderCount) return AccelCalPos::None;
    return kOrder[index];
}

// ── STATUSTEXT parsing ───────────────────────────────────────────────────────

AccelCalPos AccelCalibration::parse_statustext(const char* text)
{
    // Searched for the distinguishing word only, without regard to case: the
    // vehicle's wording is not stable enough to match exactly — it has changed
    // across releases and differs between vehicle types.
    const std::string_view t = text ? text : "";
    if (t.empty()) return AccelCalPos::None;

    // Results first. "Calibration successful", "Calibration FAILED" and
    // "Calibration cancelled" are verdicts, and testing them before the
    // orientations keeps a word that happens to appear in both from being read
    // as a request to move.
    //
    // Only from a line that is about the calibration. A vehicle being turned
    // over complains about it as it goes — "Preflight Fail: Attitude failure
    // (roll)" — and reading that "failure" as the verdict ended a run that was
    // still going.
    if (text_icontains(t, "calibration")) {
        if (text_icontains(t, "successful"))
            return AccelCalPos::Success;
        if (text_icontains(t, "failed") || text_icontains(t, "cancelled"))
            return AccelCalPos::Failed;
    }

    // Only lines that are actually asking for an orientation. Without this the
    // words below would match any passing message — a vehicle says "left" and
    // "up" for plenty of reasons that have nothing to do with a calibration.
    if (!text_icontains(t, "place") && !text_icontains(t, "position"))
        return AccelCalPos::None;

    // "nose down" / "nose up" before the bare directions: both contain a word
    // that on its own would be ambiguous, and the two-word form is the specific
    // one. "back" and "level" have no such overlap.
    if (text_icontains(t, "nose down") || text_icontains(t, "nosedown")) return AccelCalPos::NoseDown;
    if (text_icontains(t, "nose up")   || text_icontains(t, "noseup"))   return AccelCalPos::NoseUp;
    if (text_icontains(t, "level"))                                      return AccelCalPos::Level;
    if (text_icontains(t, "left"))                                       return AccelCalPos::Left;
    if (text_icontains(t, "right"))                                      return AccelCalPos::Right;
    if (text_icontains(t, "back"))                                       return AccelCalPos::Back;
    if (text_icontains(t, "down"))                                       return AccelCalPos::NoseDown;
    if (text_icontains(t, "up"))                                         return AccelCalPos::NoseUp;

    return AccelCalPos::None;
}

// ── Lifecycle ────────────────────────────────────────────────────────────────

void AccelCalibration::begin(Protocol protocol)
{
    protocol_  = protocol;
    sides_.reset();
    phase_     = Phase::Starting;
    requested_ = AccelCalPos::None;
    last_done_ = AccelCalPos::None;
    message_.clear();
    confirmed_ = 0;
}

void AccelCalibration::cancel()
{
    sides_.reset();
    phase_     = Phase::Idle;
    requested_ = AccelCalPos::None;
    last_done_ = AccelCalPos::None;
    message_.clear();
    confirmed_ = 0;
}

void AccelCalibration::set_requested(AccelCalPos pos)
{
    // The vehicle re-sends a request it thinks went unanswered. Treating the
    // repeat as a new step would advance the count without the airframe having
    // moved, so a position already confirmed is only a reminder.
    if (pos == last_done_ && phase_ == Phase::Confirming) return;

    requested_ = pos;
    phase_     = Phase::Waiting;
}

void AccelCalibration::on_command_ack(uint8_t result)
{
    if (phase_ != Phase::Starting) return;

    // MAV_RESULT_ACCEPTED, and IN_PROGRESS, which is not a verdict either.
    if (result == 0 || result == 5) return;

    phase_     = Phase::Failed;
    requested_ = AccelCalPos::None;
    message_   = std::string("The vehicle would not start the calibration: ") +
                 mav_result_text(result) + ".";
}

AccelCalibration::Side AccelCalibration::side(int index) const
{
    const AccelCalPos p = accel_cal_pos_at(index);
    if (p == AccelCalPos::None) return Side::Pending;

    if (p == requested_) return Side::Current;
    if (protocol_ == Protocol::PX4)
        return sides_.done(p) ? Side::Done : Side::Pending;

    // ArduPilot: counted, not matched by name. The vehicle asks in its own
    // order and is free to repeat one, so "everything before the count" is
    // what has actually been answered.
    return index < confirmed_ ? Side::Done : Side::Pending;
}

int AccelCalibration::confirmed_count() const
{
    if (protocol_ != Protocol::PX4) return confirmed_;
    return sides_.done_count();
}

void AccelCalibration::on_vehicle_pos(uint32_t position)
{
    // PX4 does not speak this command; anything arriving is not about its run.
    if (!running() || protocol_ == Protocol::PX4) return;

    const AccelCalPos pos = (AccelCalPos)position;

    switch (pos) {
    case AccelCalPos::Success:
        phase_     = Phase::Succeeded;
        requested_ = AccelCalPos::None;
        return;
    case AccelCalPos::Failed:
        phase_     = Phase::Failed;
        requested_ = AccelCalPos::None;
        return;
    case AccelCalPos::Level:
    case AccelCalPos::Left:
    case AccelCalPos::Right:
    case AccelCalPos::NoseDown:
    case AccelCalPos::NoseUp:
    case AccelCalPos::Back:
        set_requested(pos);
        return;
    default:
        // A value outside the enum. Nothing sensible to do with it, and
        // guessing would be worse than waiting for the next message.
        return;
    }
}

void AccelCalibration::on_statustext(const StatusText& st)
{
    if (!running()) return;

    // PX4's calibration lines, and only those: everything else a vehicle says
    // while being turned over — the preflight checks complain about attitude
    // and heading the whole time — is not about this run.
    //
    // Recognised whichever protocol the run began with: the firmware is told
    // apart by its heartbeat, and should that ever have said otherwise, the
    // vehicle announcing a PX4 calibration settles it.
    std::string_view body;
    if (px4_cal_body(st.text, body)) {
        if (protocol_ != Protocol::PX4 &&
            body.substr(0, 20) == "calibration started:")
            protocol_ = Protocol::PX4;
        if (protocol_ == Protocol::PX4) on_px4_statustext(body);
        return;
    }
    if (protocol_ == Protocol::PX4) return;

    const AccelCalPos pos = parse_statustext(st.text);
    if (pos == AccelCalPos::None) return;

    if (pos == AccelCalPos::Success) { phase_ = Phase::Succeeded; requested_ = AccelCalPos::None; }
    else if (pos == AccelCalPos::Failed) { phase_ = Phase::Failed; requested_ = AccelCalPos::None; }
    else set_requested(pos);

    // Kept whatever the phase became, so the panel can show the vehicle's own
    // wording for the verdict as readily as for a step.
    message_ = st.text;
}

// One "[cal] " line, without the prefix. The formats are PX4's own, from
// calibration_messages.h, calibration_routines.cpp and
// accelerometer_calibration.cpp.
void AccelCalibration::on_px4_statustext(std::string_view body)
{
    const auto starts = [&](std::string_view p) { return body.substr(0, p.size()) == p; };

    if (starts("calibration started:")) {
        // Another sensor's run is not this one.
        if (!text_icontains(body, "accel")) return;
        if (phase_ == Phase::Starting) phase_ = Phase::Waiting;
        message_ = "Calibration started.";
        return;
    }
    if (starts("calibration done")) {
        phase_     = Phase::Succeeded;
        requested_ = AccelCalPos::None;
        sides_.complete();
        message_   = std::string(body);
        return;
    }
    if (starts("calibration failed") || starts("calibration cancelled")) {
        phase_     = Phase::Failed;
        requested_ = AccelCalPos::None;
        message_   = std::string(body);
        return;
    }

    // Measurements and the percentage: data, not an instruction, and the
    // side count already says how far along it is.
    if (starts("progress") || text_icontains(body, "side result:")) return;

    // Any other line means the run is under way, should the start have been
    // lost on the link.
    if (phase_ == Phase::Starting) phase_ = Phase::Waiting;

    const bool about_sides = sides_.feed(body);
    requested_ = sides_.current();

    // The list itself is bookkeeping; the line after it, "hold vehicle still
    // on a pending side", is the instruction.
    if (about_sides && starts("pending:")) return;
    message_ = std::string(body);
}

AccelCalPos AccelCalibration::confirm()
{
    // PX4 confirms its own sides; there is never anything to send.
    if (protocol_ == Protocol::PX4) return AccelCalPos::None;
    if (phase_ != Phase::Waiting || requested_ == AccelCalPos::None)
        return AccelCalPos::None;

    const AccelCalPos pos = requested_;
    last_done_ = pos;
    phase_     = Phase::Confirming;
    ++confirmed_;
    return pos;
}
