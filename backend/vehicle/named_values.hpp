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

// The NAMED_VALUE_FLOAT, _INT and _STRING messages: a name and a value, as Lua scripts
// send with gcs:send_named_float(). One message id carries any number of names, so the
// last message of an id says little, and the values are kept by name instead.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <variant>

#include <mavlink/ardupilotmega/mavlink.h>

#include "backend/vehicle/message_stats.hpp"

struct NamedValue {
    std::variant<float, int32_t, std::string> value;
    uint32_t     time_boot_ms = 0;   // the vehicle's clock when it was sent
    MessageStats stats;              // of this name alone

    // As it is shown. A float to the seven digits it holds, so 3.2 is not 3.2000000477.
    std::string text() const
    {
        if (const std::string* s = std::get_if<std::string>(&value)) return *s;
        char b[32];
        if (const int32_t* i = std::get_if<int32_t>(&value)) std::snprintf(b, sizeof b, "%d", (int)*i);
        else std::snprintf(b, sizeof b, "%.7g", (double)std::get<float>(value));
        return b;
    }
};

inline bool is_named_value(uint32_t msgid)
{
    return msgid == MAVLINK_MSG_ID_NAMED_VALUE_FLOAT || msgid == MAVLINK_MSG_ID_NAMED_VALUE_INT ||
           msgid == MAVLINK_MSG_ID_NAMED_VALUE_STRING;
}

// One vehicle's, by message id and then name: the same name may be sent as a float and
// as a string, by two scripts.
class NamedValues {
public:
    // A script that makes up names without end would otherwise grow this for as long as it
    // runs. Past it the name longest unheard makes room.
    static constexpr size_t MAX = 256;

    using Key = std::pair<uint32_t, std::string>;
    using Map = std::map<Key, NamedValue>;

    // Any other message is ignored.
    void on_message(const mavlink_message_t& msg, std::chrono::steady_clock::time_point now)
    {
        std::string name;
        NamedValue  v;
        switch (msg.msgid) {
        case MAVLINK_MSG_ID_NAMED_VALUE_FLOAT: {
            mavlink_named_value_float_t d;
            mavlink_msg_named_value_float_decode(&msg, &d);
            name           = clean(d.name);
            v.value        = d.value;
            v.time_boot_ms = d.time_boot_ms;
            break;
        }
        case MAVLINK_MSG_ID_NAMED_VALUE_INT: {
            mavlink_named_value_int_t d;
            mavlink_msg_named_value_int_decode(&msg, &d);
            name           = clean(d.name);
            v.value        = d.value;
            v.time_boot_ms = d.time_boot_ms;
            break;
        }
        case MAVLINK_MSG_ID_NAMED_VALUE_STRING: {
            mavlink_named_value_string_t d;
            mavlink_msg_named_value_string_decode(&msg, &d);
            name           = clean(d.name);
            v.value        = clean(d.value);
            v.time_boot_ms = d.time_boot_ms;
            break;
        }
        default: return;
        }
        if (name.empty()) name = "(no name)";

        const Key key{ msg.msgid, std::move(name) };
        auto      it = all_.find(key);
        if (it == all_.end()) {
            if (all_.size() >= MAX) {
                auto oldest = all_.begin();
                for (auto i = all_.begin(); i != all_.end(); ++i)
                    if (i->second.stats.last_seen < oldest->second.stats.last_seen) oldest = i;
                all_.erase(oldest);
            }
            it = all_.emplace(key, NamedValue{}).first;
        }
        it->second.value        = std::move(v.value);
        it->second.time_boot_ms = v.time_boot_ms;
        it->second.stats.record(now);
    }

    const NamedValue* find(uint32_t msgid, const std::string& name) const
    {
        const auto it = all_.find({ msgid, name });
        return it != all_.end() ? &it->second : nullptr;
    }

    // Sorted by message id, then name.
    const Map& all() const { return all_; }

private:
    // A field that is full has no NUL at its end. Control characters would break the line
    // it is shown on.
    template <size_t N>
    static std::string clean(const char (&field)[N])
    {
        const void* const end = std::memchr(field, '\0', N);
        std::string s(field, end ? (size_t)(static_cast<const char*>(end) - field) : N);
        for (char& c : s)
            if ((unsigned char)c < 0x20 || c == 0x7f) c = ' ';
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s;
    }

    Map all_;
};
