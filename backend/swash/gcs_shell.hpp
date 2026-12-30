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
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "backend/vehicle/vehicle.hpp"
#include "swash/host.hpp"

class Fleet;

// Swain Shell (the swash submodule) acting on this ground station's vehicles.
//
// Swash parses and checks a line, and decides what is sent when. This is its host:
// it sends each command the way the panels do, and tells Swash what the vehicle
// answered. One line runs at a time, whichever vehicle is on screen. UI thread only.
class GcsShell {
public:
    struct Hooks {
        std::function<void(std::string_view, swash::Tone, swash::Span strong)> print;

        // Asks the operator about a line's critical commands, and settles the reply.
        std::function<swash::Pending(const swash::Confirmation&)> confirm;

        // An interlock command has gone out. No vehicle reports its interlock, so
        // the topbar shows what was last sent.
        std::function<void(VehicleId, bool high)> interlock_sent;

        // The folder that scripts are kept in, which the settings can change.
        std::function<std::string()> script_folder;
    };

    GcsShell(Fleet& fleet, Hooks hooks);
    ~GcsShell();

    void run(std::string_view line);
    void poll();       // once per frame, whether or not the console is open
    void cancel();     // sends nothing more; what was sent is not undone
    bool busy() const;

    // "(2) SYS1 alpha", for a vehicle of the line that is running.
    std::string label(uint32_t number) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
