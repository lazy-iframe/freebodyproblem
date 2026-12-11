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


#include "backend/calibration/gyro.hpp"
#include "backend/vehicle/state.hpp"   // StatusText
#include "lib/mav_result.hpp"
#include "lib/text.hpp"

#include <cstdlib>
#include <string_view>

void GyroCalibration::begin(double now, Protocol protocol)
{
    protocol_    = protocol;
    phase_       = Phase::Running;
    result_      = kNoResult;
    started_at_  = now;
    percent_     = -1;
    px4_started_ = false;
    message_.clear();
    reason_.clear();
}

void GyroCalibration::cancel()
{
    phase_       = Phase::Idle;
    result_      = kNoResult;
    started_at_  = 0.0;
    percent_     = -1;
    px4_started_ = false;
    message_.clear();
    reason_.clear();
}

void GyroCalibration::on_command_ack(uint8_t result, double now)
{
    if (!running()) return;

    // MAV_RESULT_IN_PROGRESS. Not a verdict: the vehicle is saying it has the
    // command and is working on it, and the one that decides the run is still
    // to come. The clock restarts on it — a vehicle that keeps reporting
    // progress has not gone quiet, which is the only thing the timeout is for.
    if (result == 5) {
        started_at_ = now;
        return;
    }

    // PX4's ACCEPTED is "started", not "done": the run and its verdict are
    // still to come, in text. Only a refusal ends it here.
    if (protocol_ == Protocol::PX4 && result == 0) {
        started_at_ = now;
        return;
    }

    result_ = result;
    phase_  = (result == 0) ? Phase::Succeeded : Phase::Failed;
}

void GyroCalibration::on_statustext(const StatusText& st, double now)
{
    if (!running()) return;

    std::string_view t = st.text;
    const bool cal = t.substr(0, 5) == "[cal]";
    if (cal) {
        t.remove_prefix(5);
        while (!t.empty() && t.front() == ' ') t.remove_prefix(1);
    }
    const auto starts = [&](std::string_view p) { return t.substr(0, p.size()) == p; };

    // The vehicle announcing a PX4 gyro run settles which protocol this is,
    // whatever the heartbeat suggested. Another sensor's start is not ours.
    if (cal && starts("calibration started:")) {
        if (!text_icontains(t, "gyro")) return;
        protocol_    = Protocol::PX4;
        px4_started_ = true;
        started_at_  = now;
        return;
    }
    if (protocol_ != Protocol::PX4) return;

    if (cal) {
        started_at_ = now;
        if (starts("progress")) {
            const size_t lt = t.find('<');
            if (lt != std::string_view::npos) {
                const int pct = std::atoi(std::string(t.substr(lt + 1)).c_str());
                if (pct >= 0 && pct <= 100) percent_ = pct;
            }
        } else if (starts("calibration done")) {
            if (text_icontains(t, "gyro")) {
                result_ = 0;
                phase_  = Phase::Succeeded;
            }
        } else if (starts("calibration failed") || starts("calibration cancelled")) {
            // "calibration failed: gyro" names the sensor, not the cause; the
            // error that came before it is the better answer.
            if (reason_.empty()) reason_ = std::string(t);
            phase_ = Phase::Failed;
        }
        return;
    }

    // The lines PX4 sends about this run without the prefix. Only once the
    // run has announced itself, and only these: everything else a vehicle says
    // meanwhile (the preflight checks, for one) is not about it.
    if (!px4_started_) return;
    if (text_icontains(t, "retrying")) {
        started_at_ = now;
        message_    = std::string(t);
    } else if (starts("ERROR") || text_icontains(t, "no gyros") ||
               text_icontains(t, "save failed")) {
        started_at_ = now;
        reason_     = std::string(t);
    }
}

void GyroCalibration::tick(double now)
{
    if (!running()) return;

    if (now - started_at_ >= kTimeoutSeconds) {
        result_ = kNoResult;
        phase_  = Phase::Failed;
    }
}

const char* GyroCalibration::result_text() const
{
    if (!reason_.empty()) return reason_.c_str();
    if (result_ == kNoResult) return "no reply from the vehicle";
    return mav_result_text(result_);
}
