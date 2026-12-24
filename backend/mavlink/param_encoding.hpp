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
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include <mavlink/ardupilotmega/mavlink.h>

// PARAM_VALUE and PARAM_SET carry every parameter in a float field, and there are
// two ways of putting an integer in it. ArduPilot converts it: 5 goes as 5.0f. PX4
// copies its bytes in (MAV_PROTOCOL_CAPABILITY_PARAM_ENCODE_BYTEWISE), so 5 read as
// a float is 7e-45, and a 1.0f written to it is stored as 1065353216.
//
// Everywhere else in the app a parameter's value is simply its value. These two are
// used where messages are read and written, and only for a vehicle that needs them.

namespace param_detail {

template <class T> float from_bytes(float field)
{
    T v;
    std::memcpy(&v, &field, sizeof v);
    return (float)v;
}

template <class T> float to_bytes(float value)
{
    // Rounded, and held to what the type can store.
    const double lo = (double)std::numeric_limits<T>::min();
    const double hi = (double)std::numeric_limits<T>::max();
    const T v = std::isnan(value) ? T(0) : (T)std::clamp(std::round((double)value), lo, hi);
    float field = 0.0f;
    std::memcpy(&field, &v, sizeof v);
    return field;
}

} // namespace param_detail

// The value in the field of a PARAM_VALUE whose integers are sent as bytes.
inline float param_from_bytes(float field, uint8_t type)
{
    using namespace param_detail;
    switch (type) {
    case MAV_PARAM_TYPE_UINT8:  return from_bytes<uint8_t>(field);
    case MAV_PARAM_TYPE_INT8:   return from_bytes<int8_t>(field);
    case MAV_PARAM_TYPE_UINT16: return from_bytes<uint16_t>(field);
    case MAV_PARAM_TYPE_INT16:  return from_bytes<int16_t>(field);
    case MAV_PARAM_TYPE_UINT32: return from_bytes<uint32_t>(field);
    case MAV_PARAM_TYPE_INT32:  return from_bytes<int32_t>(field);
    default:                    return field;
    }
}

// The field of a PARAM_SET for a vehicle that reads integers as bytes.
inline float param_to_bytes(float value, uint8_t type)
{
    using namespace param_detail;
    switch (type) {
    case MAV_PARAM_TYPE_UINT8:  return to_bytes<uint8_t>(value);
    case MAV_PARAM_TYPE_INT8:   return to_bytes<int8_t>(value);
    case MAV_PARAM_TYPE_UINT16: return to_bytes<uint16_t>(value);
    case MAV_PARAM_TYPE_INT16:  return to_bytes<int16_t>(value);
    case MAV_PARAM_TYPE_UINT32: return to_bytes<uint32_t>(value);
    case MAV_PARAM_TYPE_INT32:  return to_bytes<int32_t>(value);
    default:                    return value;
    }
}

inline bool param_is_integer(uint8_t type)
{
    return type != MAV_PARAM_TYPE_REAL32 && type != MAV_PARAM_TYPE_REAL64;
}
