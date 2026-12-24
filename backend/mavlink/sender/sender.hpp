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

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <winsock2.h>
#else
#  include <netinet/in.h>
#endif

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <queue>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "backend/link/connection.hpp"      // for SerialHandle
#include "backend/mavlink/parser/parser.hpp"  // for MissionItem

// Visual feedback state for a sent command
enum class CmdFlashState { Normal, Pending, Accepted, Rejected };

// MavlinkSender — thread-safe outbound MAVLink command queue.
//
// Usage:
//   UI thread  : call arm(), disarm(), takeoff(), etc. — enqueues a serialised frame
//   Recv thread: call flush(fd, dest) after each recvfrom — drains queue via sendto
//
// GCS identity follows MAVLink convention: sysid 255 unless set otherwise in Settings,
// compid=190 (MissionPlanner).

namespace signing { struct LinkKey; }
class Tlog;

class MavlinkSender {
public:
    static constexpr uint8_t GCS_SYSID_DEFAULT = 255;
    static constexpr uint8_t GCS_COMPID = 190;

    // The sysid this ground station sends as, the same for every link. Applies from the
    // next frame packed. ArduPilot takes RC overrides and manual control, and judges its
    // GCS failsafe, only by its MAV_GCS_SYSID parameter (default 255), so a value it does
    // not match leaves commands working and sticks and the failsafe not.
    static uint8_t gcs_sysid() { return s_gcs_sysid.load(std::memory_order_relaxed); }
    static void    set_gcs_sysid(uint8_t id) { s_gcs_sysid.store(id, std::memory_order_relaxed); }

    // Each sender numbers its own outgoing messages (see tx_status_ below), so
    // any number of them can exist at once.
    MavlinkSender();
    ~MavlinkSender();

    MavlinkSender(const MavlinkSender&)            = delete;
    MavlinkSender& operator=(const MavlinkSender&) = delete;

    // ── High-level commands ───────────────────────────────────────────────────

    // HEARTBEAT (#0) announcing this GCS: MAV_TYPE_GCS, autopilot INVALID,
    // MAV_STATE_ACTIVE. Broadcast rather than addressed — a heartbeat says "I
    // am here" to whoever is listening, and carries no target fields to say it
    // to anyone in particular.
    //
    // Not decoration. A vehicle counts the seconds since it last heard from a
    // ground station, and PX4 refuses to arm without one: its prearm check
    // reads "no connection to GCS". ArduPilot leaves the equivalent failsafe
    // off by default, which is why this went unnoticed for so long.
    void send_heartbeat();

    void arm   (uint8_t target_sysid, uint8_t target_compid);
    void disarm(uint8_t target_sysid, uint8_t target_compid, bool force = false);

    // MAV_CMD_NAV_TAKEOFF. What altitude_m is measured from depends on the stack:
    // home on ArduPilot, sea level on PX4. Use send_takeoff() (firmware_profile.hpp),
    // which takes a height above home and sends whichever is right.
    void takeoff(uint8_t target_sysid, uint8_t target_compid, float altitude_m);
    void takeoff_amsl(uint8_t target_sysid, uint8_t target_compid, float altitude_m);

    // ArduCopter/Plane custom_mode values (e.g. STABILIZE=0, ALT_HOLD=2, GUIDED=4)
    //
    // The ArduPilot shape of set_mode_raw() below: the whole flat mode number
    // in the custom-mode field, no submode. Kept because everything that is not
    // the mode grid wants exactly that; the grid goes through
    // send_set_mode() in backend/vehicle/firmware_profile.hpp instead, which is what
    // gets a PX4 vehicle the split encoding it needs.
    void set_mode(uint8_t target_sysid, uint8_t target_compid, uint32_t custom_mode);

    // MAV_CMD_DO_SET_MODE (176) with all three parameters spelled out.
    //
    // What belongs in them is the caller's business, because it is not the same
    // for every stack: common.xml gives param2 "Custom Mode" and param3 "Custom
    // Submode", ArduPilot uses only the former, PX4 needs both. This sender
    // holds no opinion about which — see backend/vehicle/firmware_profile.hpp.
    void set_mode_raw(uint8_t target_sysid, uint8_t target_compid,
                      float base_mode, float custom_mode, float custom_submode);

    void return_to_launch(uint8_t target_sysid, uint8_t target_compid);

    // ── Manual control ────────────────────────────────────────────────────────

    // MANUAL_CONTROL (#69) — the joystick's current position.
    //
    // Not queued. Each call replaces the frame before it, and that frame goes
    // out ahead of the queue at the next flush. A stick position is only true
    // now: a link that stalls must lose the old ones, not deliver them in order
    // once it recovers, and a parameter fetch must not hold up the sticks.
    void send_manual_control(uint8_t target_sysid, int16_t x, int16_t y, int16_t z,
                             int16_t r, uint32_t buttons);

    // The last MANUAL_CONTROL the link actually wrote, and how many it has. Not
    // the last one asked for: on a slow link most are replaced before they leave,
    // and anything showing the operator what the vehicle receives needs to know.
    struct ManualControlFrame {
        uint8_t  target = 0;
        int16_t  x = 0, y = 0, z = 0, r = 0;
        uint16_t buttons = 0, buttons2 = 0;
        uint32_t count = 0;
    };
    ManualControlFrame manual_control_sent() const;

    // RC_CHANNELS_OVERRIDE (#70) — the same treatment as MANUAL_CONTROL: each call
    // replaces the frame before it, and it goes out ahead of the queue. All 18
    // fields, with UINT16_MAX in any channel to be left alone.
    struct RcOverrideFrame {
        uint8_t  target = 0;
        uint16_t chan[18] = {};
        uint32_t count = 0;
    };
    void send_rc_override(uint8_t target_sysid, uint8_t target_compid, const uint16_t chan[18]);
    RcOverrideFrame rc_override_sent() const;

    // ── Guided flight ─────────────────────────────────────────────────────────

    // SET_POSITION_TARGET_GLOBAL_INT (#86) — "fly to this point and hold it".
    //
    // A stream message rather than a command: there is no COMMAND_ACK, and a
    // vehicle that is not in GUIDED discards it silently. Callers check the
    // mode themselves, since the wire says nothing either way.
    //
    // altitude_m is metres above home (MAV_FRAME_GLOBAL_RELATIVE_ALT_INT), the
    // same datum the takeoff altitude and the A/C overlay use. The type_mask
    // ignores velocity, acceleration, yaw and yaw rate, leaving position the
    // only field the vehicle is asked to honour — the fields the mask ignores
    // are still sent as zero, and a vehicle that mistook one for a demand
    // would be commanded to stop dead.
    // MAV_CMD_DO_REPOSITION (192) — "fly to this point and hold there", as a
    // COMMAND_INT.
    //
    // The other half of goto_position() below: same intent, different stack.
    // PX4 ignores SET_POSITION_TARGET_GLOBAL_INT outside OFFBOARD — tested
    // in Hold, one-shot and streamed at 5 Hz, and it does not move — but acts
    // on this from Hold and Mission. Being a command it also ACKs, so a refusal
    // is visible where an ignored setpoint message is silent.
    //
    // COMMAND_INT rather than COMMAND_LONG because the position is carried in
    // int32 degE7 fields. Through COMMAND_LONG's floats, 1e-7 of a degree loses
    // roughly a metre.
    //
    // altitude_m is metres above sea level, unlike goto_position()'s. PX4 does not
    // look at the frame of this command: a height above home is flown to as if it
    // were above sea level, which is into the ground wherever home is higher.
    void reposition(uint8_t target_sysid, uint8_t target_compid,
                    double lat_deg, double lon_deg, float altitude_m);

    void goto_position(uint8_t target_sysid, uint8_t target_compid,
                       double lat_deg, double lon_deg, float altitude_m);

    // MAV_CMD_DO_AUX_FUNCTION (218): trigger any ArduPilot auxiliary function.
    // function: RCx_OPTION value (e.g. 32 = motor interlock)
    // switch_pos: 0 = LOW, 1 = MIDDLE, 2 = HIGH
    void do_aux_function(uint8_t target_sysid, uint8_t target_compid,
                         uint16_t function, uint8_t switch_pos);

    // MAV_CMD_DO_SET_SERVO (183): set a servo output channel directly.
    // servo_num: 1-based servo output number
    // pwm_us: pulse width in microseconds (typical range 1000–2000)
    void do_set_servo(uint8_t target_sysid, uint8_t target_compid,
                      uint8_t servo_num, uint16_t pwm_us);

    // Request a specific MAVLink message at a fixed interval.
    // Sends MAV_CMD_SET_MESSAGE_INTERVAL (511).
    // interval_us: microseconds between messages (-1 = disable, 0 = autopilot default)
    void request_message_interval(uint8_t target_sysid, uint8_t target_compid,
                                  uint32_t message_id, int32_t interval_us);

    // As request_message_interval, but never slowing a message down: a no-op
    // when it has already been asked for at `interval_us` or faster. For a
    // panel that only needs a message to arrive at all — it must not undo a
    // faster rate the connect burst or the operator set.
    void request_message_interval_at_least(uint8_t target_sysid, uint8_t target_compid,
                                           uint32_t message_id, int32_t interval_us);

    // Every interval asked for above, by message id, the latest for each —
    // whoever asked: the connect burst, or the operator on the MAVLink tab.
    // The vehicle thread holds the vehicle to the positive ones.
    std::unordered_map<uint32_t, int32_t> requested_intervals() const;

    // Request AUTOPILOT_VERSION (#148) through MAV_CMD_REQUEST_AUTOPILOT_CAPABILITIES
    // (520). Deprecated in the common set in favour of request_message(148),
    // which is what the connect burst sends first; PX4 after v1.17 no longer
    // answers this one. Kept as the fallback for stacks that predate 512.
    void request_autopilot_capabilities(uint8_t target_sysid, uint8_t target_compid);

    // MAV_CMD_DO_SEND_BANNER (42428, ardupilotmega) — ArduPilot answers with its
    // banner STATUSTEXTs, the first of which names the firmware ("ArduCopter
    // V4.7.1 (…)"). The one way to tell Copter from Plane that does not depend
    // on the HEARTBEAT type; see vehicle/kind.hpp.
    void request_banner(uint8_t target_sysid, uint8_t target_compid);

    // Ask for AVAILABLE_MODES (#435) at mode_index 0. The spec calls this the
    // "all modes" form, but ArduPilot answers it with index 1 alone — its value
    // is the number_modes field, which tells the caller how far to enumerate.
    // Flight stacks predating the standard modes protocol do not answer at all,
    // so callers must tolerate an empty mode list.
    void request_available_modes(uint8_t target_sysid, uint8_t target_compid);

    // Ask for one specific 1-based mode_index. This is the only form ArduPilot
    // honours per-mode, so a full list means walking 1..number_modes.
    void request_available_mode(uint8_t target_sysid, uint8_t target_compid,
                                uint8_t mode_index);

    // Send any message at all: its id and its payload as it goes on the wire.
    // What plugins (plugins/fbp_plugin.h) reach the rest of MAVLink through;
    // numbered, signed and logged like every other frame. `crc_extra` is the
    // message's CRC seed, or negative to look it up, and false is a message
    // this dialect does not define arriving without one.
    bool send_message(uint32_t msgid, const uint8_t* payload, uint8_t len, int crc_extra = -1);

    // Send any MAV_CMD as a COMMAND_LONG. The named commands above cover what
    // the GCS itself issues; this is the escape hatch plugins and
    // payload-specific code use to reach commands the UI does not model.
    void command_long(uint8_t target_sysid, uint8_t target_compid, uint16_t cmd,
                      float p1 = 0.f, float p2 = 0.f, float p3 = 0.f,
                      float p4 = 0.f, float p5 = 0.f, float p6 = 0.f,
                      float p7 = 0.f);

    // MAV_CMD_REQUEST_MESSAGE (512) — ask a component to send one message now.
    // The general form of the two named requests above; used for the ones a
    // vehicle only sends when asked, such as AUTOPILOT_VERSION (148) and
    // COMPONENT_INFORMATION (395).
    //
    // Addressed like everything else here, which for this command matters: a
    // compass or IMU with its own MAV_COMP_ID answers for itself, and asking
    // the autopilot gets the autopilot's answer.
    void request_message(uint8_t target_sysid, uint8_t target_compid,
                         uint16_t message_id);

    // ── System shell ─────────────────────────────────────────────────────────

    // Type into the vehicle's shell, starting it if it is not running. Sent as
    // SERIAL_CONTROL to SERIAL_CONTROL_DEV_SHELL, split over as many messages as
    // the text needs. Nothing acknowledges these: a lost one is lost typing.
    void shell_write(uint8_t target_sysid, uint8_t target_compid, std::string_view text);

    // End the shell, giving the vehicle back the memory it runs in.
    void shell_close(uint8_t target_sysid, uint8_t target_compid);

    // ── Sensor calibration ───────────────────────────────────────────────────

    // MAV_CMD_PREFLIGHT_CALIBRATION (241). One sensor per message: the command
    // takes a parameter per sensor and the spec is explicit that all the others
    // must be zero, so this is the raw form and the named helpers below are the
    // only shapes the GCS itself sends.
    void preflight_calibration(uint8_t target_sysid, uint8_t target_compid,
                               float gyro = 0.f, float mag = 0.f, float baro = 0.f,
                               float rc = 0.f, float accel = 0.f, float airspeed = 0.f,
                               float esc = 0.f);

    // Begin the six-position accelerometer calibration: PREFLIGHT_CALIBRATION
    // with the accelerometer parameter at 1.
    //
    // The vehicle then drives the exchange. It asks for each orientation twice
    // over — once as a STATUSTEXT for the operator to read, once as a
    // MAV_CMD_ACCELCAL_VEHICLE_POS command carrying the position as an enum —
    // and waits for send_accelcal_vehicle_pos() before moving to the next.
    void calibrate_accelerometer(uint8_t target_sysid, uint8_t target_compid);

    // Begin a gyroscope calibration: PREFLIGHT_CALIBRATION with the gyro
    // parameter at 1.
    //
    // Unlike the accelerometer there is no exchange to follow — the vehicle
    // samples its own gyros while it sits still, then answers with the
    // COMMAND_ACK for this command. It must not be moved while it does.
    void calibrate_gyroscope(uint8_t target_sysid, uint8_t target_compid);

    // Begin a magnetometer calibration the way ArduPilot expects one:
    // MAV_CMD_DO_START_MAG_CAL (42424), the command written for this job.
    //
    // Its parameters, and the ones chosen here:
    //   param1  bitmask of compasses; 0 is "every one you can start"
    //   param2  retry on failure         — 1, so a bad run is retried onboard
    //   param3  autosave                 — 0, so the offsets wait to be accepted
    //   param4  delay before starting    — 0
    //   param5  autoreboot               — 0, never: rebooting is the operator's
    //
    // autosave is deliberately off. The vehicle calculates the offsets and holds
    // them, and nothing is written until accept_mag_cal() below — so a fit the
    // operator can see and dislike is one they can still walk away from.
    void start_mag_cal(uint8_t target_sysid, uint8_t target_compid);

    // MAV_CMD_DO_ACCEPT_MAG_CAL (42425) — commit the offsets from the run that
    // just finished. param1 is a bitmask of compasses; 0 is all of them, which
    // is what a calibration of all of them accepts.
    void accept_mag_cal(uint8_t target_sysid, uint8_t target_compid);

    // MAV_CMD_DO_CANCEL_MAG_CAL (42426) — stop a running compass calibration
    // and keep the old offsets. Its own command: the all-zero
    // PREFLIGHT_CALIBRATION below is how the accelerometer routine is
    // withdrawn, and would leave this one running.
    void cancel_mag_cal(uint8_t target_sysid, uint8_t target_compid);

    // Begin a magnetometer calibration the portable way: PREFLIGHT_CALIBRATION
    // with the magnetometer parameter at 1.
    //
    // For PX4, which has no DO_START_MAG_CAL. ArduPilot accepts this too and
    // starts the same routine, but with autosave on and nothing to accept, so
    // the panel uses start_mag_cal() there and keeps this for the other stack.
    void calibrate_magnetometer(uint8_t target_sysid, uint8_t target_compid);

    // Abandon a calibration in progress: PREFLIGHT_CALIBRATION with every
    // parameter zero, which is how a GCS withdraws the request.
    void cancel_calibration(uint8_t target_sysid, uint8_t target_compid);

    // PX4's radio calibration mode: PREFLIGHT_CALIBRATION with param4 = 1. The
    // vehicle measures nothing itself; it stops acting on RC input (and refuses
    // to arm) so the sticks can be swept without flying anything, until
    // end_rc_calibration() — the all-zero form, which PX4 reads as "RC
    // calibration ended" (Commander.cpp). ArduPilot has no such mode.
    void begin_rc_calibration(uint8_t target_sysid, uint8_t target_compid);
    void end_rc_calibration(uint8_t target_sysid, uint8_t target_compid);

    // MAV_CMD_ACCELCAL_VEHICLE_POS (42429) — "the vehicle is now in this
    // position". `position` is an ACCELCAL_VEHICLE_POS value.
    void send_accelcal_vehicle_pos(uint8_t target_sysid, uint8_t target_compid,
                                   uint32_t position);

    // MAV_CMD_PREFLIGHT_REBOOT_SHUTDOWN (246), param1=1 — restart the
    // autopilot. ArduPilot stores new accelerometer offsets but keeps flying on
    // the ones it booted with, so a calibration is not in force until this.
    //
    // Expect no reply and expect the link to drop: the vehicle stops answering
    // immediately, and over USB it takes its serial device with it.
    void reboot_autopilot(uint8_t target_sysid, uint8_t target_compid);

    // SETUP_SIGNING (#256): hands this ground station's key to one vehicle, or with
    // `install` false tells it to stop signing. Addressed, never broadcast, and in
    // the clear: only over a link the operator trusts. ArduPilot refuses it armed.
    // Installs its connection's key: false if asked to with none. There is no reply:
    // the vehicle's next heartbeat being signed, or not, is the answer.
    bool setup_signing(uint8_t target_sysid, uint8_t target_compid, bool install);

    // The connection this sender signs for. Nothing is signed until it is set.
    void set_signing_link(signing::LinkKey* link) { signing_link_.store(link, std::memory_order_relaxed); }

    // Where each frame is recorded once the transport has taken it. Set before
    // the sender is shared between threads, and left unset on one that belongs
    // to no vehicle.
    void set_tlog(Tlog* log) { tlog_ = log; }

    // What this sender has put on the wire, per message ID, for the MAVLink
    // inspector: the same counts and rates the parser keeps for what arrives,
    // and the last frame of each ID decoded back into a message. Recorded in
    // drain(), so only frames the transport took are counted. Copied out under
    // the queue lock; call from the vehicle thread when publishing a snapshot.
    void tx_traffic(std::unordered_map<uint32_t, MessageStats>&      stats,
                    std::unordered_map<uint32_t, mavlink_message_t>& last) const;

    // How many reboots have been asked of this vehicle, from any panel. The
    // event log marks each one, so the operator can see where the messages
    // they asked for a restart after begin — whichever button did the asking.
    uint32_t reboot_requests() const
    { return reboot_requests_.load(std::memory_order_relaxed); }

    // Request all parameters (PARAM_REQUEST_LIST #21).
    // FC responds with a stream of PARAM_VALUE (#22) messages.
    void request_param_list(uint8_t target_sysid, uint8_t target_compid);

    // Counter bumped every time a PARAM_REQUEST_LIST is queued, by whoever
    // queues it — the PARAMS tab, a plugin, or the link thread's own retry.
    //
    // The link thread watches it to know a bulk fetch is genuinely in flight,
    // which cannot be inferred from the PARAM_VALUEs arriving. A vehicle
    // volunteers a PARAM_VALUE for every parameter it changes, and this GCS
    // causes such a change itself: SET_MESSAGE_INTERVAL writes the vehicle's
    // stream-rate parameters, so configuring telemetry rates on connect draws
    // back an unsolicited PARAM_VALUE whose param_count field is the vehicle's
    // whole parameter total. Counting arrivals alone, that is indistinguishable
    // from a fetch that stalled one message in.
    uint32_t param_list_seq() const;

    // Re-request a single parameter by index (PARAM_REQUEST_READ #20).
    // Used to fill gaps caused by UDP packet loss during a bulk fetch.
    void request_param_read(uint8_t target_sysid, uint8_t target_compid,
                            int16_t param_index);

    // The same by name, for the few parameters wanted without a full fetch.
    void request_param_read(uint8_t target_sysid, uint8_t target_compid,
                            const char* param_id);

    // Whether this vehicle takes integer parameters as bytes; see
    // backend/mavlink/param_encoding.hpp. Vehicle says so once it knows the stack.
    void set_params_as_bytes(bool on) { params_as_bytes_.store(on, std::memory_order_relaxed); }

    // Write a single parameter (PARAM_SET #23).
    // FC echoes the accepted value back as a PARAM_VALUE message.
    void set_param(uint8_t target_sysid, uint8_t target_compid,
                   const char* param_id, float value, uint8_t param_type);

    // Write a single parameter through the extended protocol (PARAM_EXT_SET
    // #323). Same shape as set_param() deliberately — a caller swaps one for
    // the other and changes nothing else — but `param_type` is a
    // MAV_PARAM_EXT_TYPE rather than a MAV_PARAM_TYPE, and the reply is a
    // PARAM_EXT_ACK (#324) naming the parameter and its verdict rather than a
    // bare PARAM_VALUE echo.
    //
    // The value is carried in the message's 128-byte payload in the type's own
    // byte representation, which is what makes this protocol able to write
    // integers a float cannot hold exactly. This signature still takes a float,
    // for symmetry with set_param() and because everything the GCS writes
    // through it is well inside float's exact-integer range; a caller needing
    // the full width of an INT64 parameter wants a different entry point.
    void set_param_ext(uint8_t target_sysid, uint8_t target_compid,
                       const char* param_id, float value, uint8_t param_type);

    // ── Mission protocol ─────────────────────────────────────────────────────
    //
    // `type` is the MAV_MISSION_TYPE of the list: the plan by default, or the
    // geofence (MAV_MISSION_TYPE_FENCE), which travels on the same messages.

    // Send MISSION_REQUEST_LIST (#43) — FC responds with MISSION_COUNT (#44).
    void request_mission_list(uint8_t target_sysid, uint8_t target_compid,
                              uint8_t type = MAV_MISSION_TYPE_MISSION);

    // Send MISSION_REQUEST_INT (#51) for a specific sequence number.
    // FC responds with MISSION_ITEM_INT (#73).
    void request_mission_item(uint8_t target_sysid, uint8_t target_compid,
                              uint16_t seq, uint8_t type = MAV_MISSION_TYPE_MISSION);

    // Send MISSION_ACK (#47) to signal successful receipt of all items.
    void send_mission_ack(uint8_t target_sysid, uint8_t target_compid,
                          uint8_t type = MAV_MISSION_TYPE_MISSION);

    // Send TIMESYNC (#111), either half of the exchange. A request is
    // tc1 = 0, ts1 = our clock, broadcast (target ids 0); a reply carries our
    // clock in tc1, the requester's ts1 back unchanged, and is addressed to
    // that requester as the spec requires. See backend/mavlink/timesync.hpp — this
    // only puts the numbers on the wire.
    void send_timesync(uint8_t target_sysid, uint8_t target_compid,
                       int64_t tc1, int64_t ts1);

    // Begin mission upload — sends MISSION_COUNT and stores the item vector.
    // FC will then send MISSION_REQUEST_INT per item; link thread serves
    // each request by calling send_mission_item_at().
    // Each list type keeps its own stored items, so a fence upload and a
    // mission upload never serve each other's requests.
    void start_upload(uint8_t target_sysid, uint8_t target_compid,
                      std::vector<MissionItem> items,
                      uint8_t type = MAV_MISSION_TYPE_MISSION);

    // Send MISSION_ITEM_INT for seq from the stored upload vector.
    // Called by the link thread when parser.pending_item_reqs() is drained.
    void send_mission_item_at(uint8_t target_sysid, uint8_t target_compid,
                              uint16_t seq, uint8_t type = MAV_MISSION_TYPE_MISSION);

    // Discard stored upload items (call after MISSION_ACK or abort).
    void clear_upload(uint8_t type = MAV_MISSION_TYPE_MISSION);

    // True while upload items are stored (cleared by clear_upload()).
    bool upload_active(uint8_t type = MAV_MISSION_TYPE_MISSION) const;

    // ── Transport ─────────────────────────────────────────────────────────────

    // Drain all queued frames via sendto() (UDP).
    void flush(int fd, const sockaddr_in& dest);

    // Drain all queued frames to a connected TCP socket.
    void flush_stream(int fd);

    // Drain all queued frames to an open serial port.
    void flush_serial(SerialHandle h);

    // ── Retries for batch commands ────────────────────────────────────────────
    //
    // A command goes out once: this ground station sends nothing the operator
    // did not ask for. The one exception is a command sent to several vehicles
    // at once. A swarm of a hundred on one link loses the odd packet, and one
    // lost COMMAND_LONG or COMMAND_ACK leaves that vehicle out of the set, with
    // nothing on screen to say so. So while a BatchRetry is alive, every
    // COMMAND_LONG this thread queues — on any sender — is sent again until it
    // is acknowledged, up to COMMAND_TRIES in all, RETRY_INTERVAL apart, with
    // the confirmation field counting the resends as the protocol asks.
    //
    // Thread-local, so a command the vehicle thread queues meanwhile (a
    // REQUEST_MESSAGE, say) is never mistaken for part of the batch.
    static constexpr int COMMAND_TRIES = 3;
    static constexpr std::chrono::milliseconds RETRY_INTERVAL { 1000 };

    class BatchRetry {
    public:
        // `enable` false makes this a no-op: a batch of one is not a batch.
        explicit BatchRetry(bool enable);
        ~BatchRetry();
        BatchRetry(const BatchRetry&)            = delete;
        BatchRetry& operator=(const BatchRetry&) = delete;
    private:
        bool prev_;
    };

    // Link thread, before flushing: queues the resends that have come due, and
    // logs the commands that ran out of tries without an ACK.
    void queue_due_retries();

    // ── ACK feedback ──────────────────────────────────────────────────────────

    // Called from recv thread when COMMAND_ACK arrives
    void notify_ack(uint16_t command, uint8_t result);

    // The last COMMAND_ACK for a command, and how many there have been. Note the
    // count, send, and an answer has come once it is higher. Kept for good, where
    // query_flash() is over in 600 ms.
    struct Ack { uint32_t count = 0; uint8_t result = 0; };
    Ack last_ack(uint16_t cmd) const;

    // Called from UI thread to colour a button; returns Normal when no entry
    // Flash duration: ~600 ms for Accepted/Rejected, then returns to Normal
    CmdFlashState query_flash(uint16_t cmd) const;

    // The same, for a button that is one of several sending `cmd` with
    // different parameters — one per flight mode. COMMAND_ACK names only the
    // command, so the ACK is credited to the last `cmd` sent, and this answers
    // Normal unless that one carried these first three parameters: pressing
    // Hold must not light every other button that also goes out as
    // DO_SET_STANDARD_MODE.
    CmdFlashState query_flash(uint16_t cmd, float p1, float p2, float p3) const;

private:
    inline static std::atomic<uint8_t> s_gcs_sysid { GCS_SYSID_DEFAULT };

    // The body of the three flush variants; `write` puts one frame on the wire
    // and returns what the transport returned.
    template <class Write> void drain(Write write);

    // One SERIAL_CONTROL to the shell; `text` fits its data field.
    void enqueue_shell(uint8_t tsys, uint8_t tcomp, uint8_t flags, std::string_view text);

    // Serialise a COMMAND_LONG and push onto the queue
    void enqueue_command_long(uint8_t tsys, uint8_t tcomp, uint16_t cmd,
                              float p1 = 0.f, float p2 = 0.f, float p3 = 0.f,
                              float p4 = 0.f, float p5 = 0.f, float p6 = 0.f,
                              float p7 = 0.f);

    // Packs one COMMAND_LONG, with the given confirmation count, as a frame.
    std::vector<uint8_t> pack_command_long(uint8_t tsys, uint8_t tcomp, uint16_t cmd,
                                           uint8_t confirmation, const float (&p)[7]);

    // A batch command awaiting its ACK. `sent` counts the transmissions so far.
    struct Retry {
        uint8_t  tsys, tcomp;
        uint16_t cmd;
        float    p[7];
        int      sent;
        std::chrono::steady_clock::time_point due;
    };

    struct CmdState {
        CmdFlashState state = CmdFlashState::Normal;
        std::chrono::steady_clock::time_point changed_at{};
        float p1 = 0.f, p2 = 0.f, p3 = 0.f;   // of the last one sent
    };

    // This sender's outgoing sequence counter, packed through the generated
    // mavlink_msg_*_pack_status() functions.
    //
    // The library's other pack functions keep that counter in a global table of
    // "channels", MAVLINK_COMM_NUM_BUFFERS long — sixteen on desktop — which
    // would cap the fleet at that many senders. Senders must not share one:
    // each vehicle counts the gaps in the GCS's sequence to estimate link
    // quality, so a shared counter reads to every vehicle as heavy packet loss.
    // A counter per sender has neither problem. Packing can happen on the UI
    // thread and the vehicle thread at once, so it is held under tx_mtx_.
    mavlink_status_t                        tx_status_ {};
    std::atomic<signing::LinkKey*>          signing_link_ { nullptr };
    std::vector<uint8_t>                    signed_frame_;   // under mtx_; see drain()
    Tlog*                                   tlog_ = nullptr;
    // Outbound traffic, under mtx_; see tx_traffic().
    std::unordered_map<uint32_t, MessageStats>      tx_stats_;
    std::unordered_map<uint32_t, mavlink_message_t> tx_last_;
    std::mutex                              tx_mtx_;

    mutable std::mutex                      mtx_;
    std::queue<std::vector<uint8_t>>        queue_;
    std::vector<uint8_t>                    manual_frame_;  // under mtx_; see send_manual_control()
    ManualControlFrame                      manual_pending_; // under mtx_; what manual_frame_ holds
    ManualControlFrame                      manual_sent_;    // under mtx_
    std::vector<uint8_t>                    rc_frame_;       // under mtx_; see send_rc_override()
    RcOverrideFrame                         rc_pending_;     // under mtx_; what rc_frame_ holds
    RcOverrideFrame                         rc_sent_;        // under mtx_
    std::atomic<uint32_t>                   param_list_seq_ { 0 };
    std::atomic<bool>                       params_as_bytes_ { false };
    std::atomic<uint32_t>                   reboot_requests_ { 0 };
    mutable std::unordered_map<uint16_t, CmdState> cmd_states_;
    std::unordered_map<uint16_t, Ack>       acks_;       // under mtx_
    std::vector<Retry>                      retries_;    // under mtx_
    std::unordered_map<uint32_t, int32_t>   intervals_;  // under mtx_; see requested_intervals()

    // Indexed by MAV_MISSION_TYPE: mission, fence, rally.
    std::vector<MissionItem>                upload_items_[3];
};
