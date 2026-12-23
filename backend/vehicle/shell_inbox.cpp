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


#include "backend/vehicle/shell_inbox.hpp"

#include <algorithm>

#include "backend/mavlink/sender/sender.hpp"   // gcs_sysid

void ShellInbox::on_message(const mavlink_message_t& msg)
{
    if (msg.msgid != MAVLINK_MSG_ID_SERIAL_CONTROL) return;

    mavlink_serial_control_t sc;
    mavlink_msg_serial_control_decode(&msg, &sc);
    if (sc.device != SERIAL_CONTROL_DEV_SHELL)    return;
    if (!(sc.flags & SERIAL_CONTROL_FLAG_REPLY))  return;

    // Another ground station's shell, on a link both can hear. Zero is firmware
    // from before the message carried a target.
    if (sc.target_system != 0 && sc.target_system != MavlinkSender::gcs_sysid()) return;

    const size_t n = std::min<size_t>(sc.count, sizeof(sc.data));
    std::lock_guard<std::mutex> lk(mtx_);
    bytes_.append(reinterpret_cast<const char*>(sc.data), n);
    if (bytes_.size() > MAX_BYTES) bytes_.erase(0, bytes_.size() - MAX_BYTES);
}

std::string ShellInbox::take()
{
    std::string out;
    std::lock_guard<std::mutex> lk(mtx_);
    out.swap(bytes_);
    return out;
}
