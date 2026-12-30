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

// NAMED_VALUE_FLOAT, _INT and _STRING kept by name, and how their values are shown.

#include "backend/vehicle/named_values.hpp"

#include <cstdio>
#include <limits>

static int failures = 0;
static void expect(bool ok, const char* what)
{
    if (!ok) { ++failures; std::printf("FAIL: %s\n", what); }
}

// Fields as they are sent: the NUL is left out where they are full.
static mavlink_message_t named_float(const char* name, float v)
{
    char n[10] = {};
    std::strncpy(n, name, sizeof n);
    mavlink_message_t m;
    mavlink_msg_named_value_float_pack(1, 1, &m, 1234, n, v);
    return m;
}
static mavlink_message_t named_int(const char* name, int32_t v)
{
    char n[10] = {};
    std::strncpy(n, name, sizeof n);
    mavlink_message_t m;
    mavlink_msg_named_value_int_pack(1, 1, &m, 1234, n, v);
    return m;
}
static mavlink_message_t named_string(const char* name, const std::string& v)
{
    char n[10] = {}, s[64] = {};
    std::strncpy(n, name, sizeof n);
    std::strncpy(s, v.c_str(), sizeof s);
    mavlink_message_t m;
    mavlink_msg_named_value_string_pack(1, 1, &m, 1234, n, s);
    return m;
}

int main()
{
    using Clock = std::chrono::steady_clock;
    constexpr uint32_t F = MAVLINK_MSG_ID_NAMED_VALUE_FLOAT, I = MAVLINK_MSG_ID_NAMED_VALUE_INT,
                       S = MAVLINK_MSG_ID_NAMED_VALUE_STRING;
    const Clock::time_point t0 = Clock::now();
    NamedValues n;
    const auto text = [&](uint32_t id, const char* name) {
        const NamedValue* v = n.find(id, name);
        return v ? v->text() : std::string("none");
    };

    n.on_message(named_float("FLOW", 3.2f), t0);
    n.on_message(named_float("TEMP", -40.0f), t0);
    n.on_message(named_int("FLOW", 2147483647), t0);
    n.on_message(named_string("FLOW", "on"), t0);
    expect(n.all().size() == 4, "one for each name and type");
    expect(text(F, "FLOW") == "3.2" && text(F, "TEMP") == "-40", "floats do not replace each other");
    expect(text(I, "FLOW") == "2147483647" && text(S, "FLOW") == "on", "nor the other types");
    expect(text(F, "NONE") == "none" && text(I, "TEMP") == "none", "what was not sent is not there");

    n.on_message(named_float("FLOW", 123456.7f), t0 + std::chrono::seconds(1));
    expect(text(F, "FLOW") == "123456.7" && text(F, "TEMP") == "-40", "a new value, in full");
    expect(n.find(F, "FLOW")->stats.count == 2 && n.find(F, "TEMP")->stats.count == 1, "each counted by itself");
    expect(n.find(F, "FLOW")->time_boot_ms == 1234, "when it was sent");
    n.on_message(named_int("FLOW", -5), t0);
    expect(text(I, "FLOW") == "-5", "a negative integer");
    n.on_message(named_float("FLOW", std::numeric_limits<float>::quiet_NaN()), t0);
    expect(text(F, "FLOW").find("nan") != std::string::npos, "not a number");

    const std::string full(64, 'x');
    n.on_message(named_string("ABCDEFGHIJ", full), t0);
    expect(text(S, "ABCDEFGHIJ") == full, "fields that are full, with no NUL");
    n.on_message(named_string("LINES", "a\nb\t "), t0);
    expect(text(S, "LINES") == "a b", "nothing that breaks the line");
    n.on_message(named_string("EMPTY", ""), t0);
    expect(n.find(S, "EMPTY") && text(S, "EMPTY").empty(), "an empty string is a value");
    n.on_message(named_float("", 1.0f), t0);
    expect(text(F, "(no name)") == "1", "without a name");

    const size_t before = n.all().size();
    mavlink_message_t other;
    mavlink_msg_attitude_pack(1, 1, &other, 0, 0, 0, 0, 0, 0, 0);
    n.on_message(other, t0);
    expect(n.all().size() == before, "no other message");

    n.on_message(named_float("KEEP", 1.0f), t0 + std::chrono::hours(1));
    for (int i = 0; i < 1000; ++i)
        n.on_message(named_int(("N" + std::to_string(i)).c_str(), i), t0 + std::chrono::seconds(10 + i));
    expect(n.all().size() == NamedValues::MAX, "names without end stop at the most");
    expect(text(I, "N999") == "999" && text(I, "N0") == "none" && text(F, "KEEP") == "1", "the longest unheard goes");

    if (failures) return 1;
    std::puts("ok");
    return 0;
}
