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

#include <mutex>
#include <string>

#include "backend/mavlink/parser/parser.hpp"   // mavlink_message_t

// What the vehicle's shell has printed and the console has not yet taken.
//
// Apart from the snapshot on purpose. A snapshot is the latest of everything
// and is copied whole, many times a second; shell output is a byte stream, of
// which every byte has to reach the terminal once and in order.
//
// The vehicle thread adds, the UI thread takes.
class ShellInbox {
public:
    // A SERIAL_CONTROL reply from the vehicle's shell; any other message is ignored.
    void on_message(const mavlink_message_t& msg);

    // Everything since the last call.
    std::string take();

private:
    // Nothing is taken while the window is minimised or hung. Past this the
    // oldest output goes, as it would scroll out of a terminal.
    static constexpr size_t MAX_BYTES = 256 * 1024;

    std::mutex  mtx_;
    std::string bytes_;
};
