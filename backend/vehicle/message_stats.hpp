/**************************************************************************
 * Copyright (C) 2026  The Free Body Problem contributors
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

#include <algorithm>
#include <chrono>
#include <cstdint>

// How many of one message have come, and how fast.
struct MessageStats {
    uint64_t count   = 0;
    double   rate_hz = 0.0;   // messages per second over the last whole window
    std::chrono::steady_clock::time_point last_seen{};

    // The window being counted: opened at a message, closed at the first one
    // RATE_WINDOW_S or more later, the rate then the intervals counted over
    // the time they took. A count, not a smoothed instantaneous rate: the
    // messages reach the parser in batches, so the gap between two of them
    // says little about the rate, while the count over a second is exact.
    std::chrono::steady_clock::time_point win_start{};
    uint32_t win_count = 0;
    static constexpr double RATE_WINDOW_S = 1.0;

    // Counts one message at `now`. Until the first window closes, its count so
    // far stands in once it spans a quarter second, so a new message shows a
    // rate within a few arrivals — but not from a burst that landed in one
    // batch, whose span is next to nothing. A message back after a long
    // silence starts again, rather than showing the rate it had before.
    void record(std::chrono::steady_clock::time_point now) {
        if (count == 0 || now - last_seen > std::chrono::seconds(10)) {
            win_start = now;
            win_count = 0;
            rate_hz   = 0.0;
        } else {
            ++win_count;
            const double el = std::chrono::duration<double>(now - win_start).count();
            if (el >= RATE_WINDOW_S) {
                rate_hz   = win_count / el;
                win_start = now;
                win_count = 0;
            } else if (rate_hz <= 0.0 && win_count >= 3 && el >= 0.25) {
                rate_hz = win_count / el;
            }
        }
        last_seen = now;
        ++count;
    }

    // The rate, unless the message has stopped: then it falls as the silence
    // grows, so a stream that ends does not stay on the screen. Overdue only
    // past two of its intervals and a quarter second more — the screen reads
    // a snapshot up to a publish interval old, and judging a message late by
    // that would mark every steady stream down.
    double effective_rate_hz() const {
        if (count == 0 || rate_hz <= 0.0) return 0.0;
        const auto   now = std::chrono::steady_clock::now();
        const double dt  = std::chrono::duration<double>(now - last_seen).count();
        const double due = 2.0 / rate_hz + 0.25;
        if (dt <= due) return rate_hz;
        return std::min(rate_hz, 1.0 / (dt - due + 1.0 / rate_hz));
    }
};
