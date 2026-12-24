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

// Integer parameters on a stack that sends their bytes in the float field, as PX4
// does. The first check is a value read off a real PX4: SYS_AUTOSTART 10040.

#include "backend/mavlink/param_encoding.hpp"

#include <cstdio>

static int failures = 0;

static void expect(bool ok, const char* what)
{
    if (!ok) { ++failures; std::printf("FAIL: %s\n", what); }
}

int main()
{
    expect(param_from_bytes(1.4069036581821163e-41f, MAV_PARAM_TYPE_INT32) == 10040.0f,
           "SYS_AUTOSTART reads as 10040");

    for (int32_t v = -70000; v <= 70000; ++v) {
        const float f = (float)v;
        if (param_from_bytes(param_to_bytes(f, MAV_PARAM_TYPE_INT32), MAV_PARAM_TYPE_INT32) != f)
            expect(false, "an INT32 survives being written and read");
        if (v >= -128 && v <= 127 &&
            param_from_bytes(param_to_bytes(f, MAV_PARAM_TYPE_INT8), MAV_PARAM_TYPE_INT8) != f)
            expect(false, "an INT8 survives being written and read");
        if (v >= 0 && v <= 65535 &&
            param_from_bytes(param_to_bytes(f, MAV_PARAM_TYPE_UINT16), MAV_PARAM_TYPE_UINT16) != f)
            expect(false, "a UINT16 survives being written and read");
    }

    // A sensor's device id takes 24 bits, the most a float holds exactly.
    expect(param_from_bytes(param_to_bytes(16777215.0f, MAV_PARAM_TYPE_INT32),
                            MAV_PARAM_TYPE_INT32) == 16777215.0f, "24 bits survive");

    expect(param_from_bytes(param_to_bytes(300.0f, MAV_PARAM_TYPE_UINT8),
                            MAV_PARAM_TYPE_UINT8) == 255.0f, "too large is held to the type's most");
    expect(param_from_bytes(param_to_bytes(-1.0f, MAV_PARAM_TYPE_UINT8),
                            MAV_PARAM_TYPE_UINT8) == 0.0f, "too small is held to its least");

    expect(param_to_bytes(0.35f, MAV_PARAM_TYPE_REAL32) == 0.35f, "a float is left alone");
    expect(param_from_bytes(0.35f, MAV_PARAM_TYPE_REAL32) == 0.35f, "a float is left alone");

    if (failures) return 1;
    std::puts("OK");
}
