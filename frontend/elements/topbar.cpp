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


#include "frontend/elements/topbar.hpp"
#include "backend/vehicle/firmware_profile.hpp"
#include "frontend/source/layout.hpp"
#include "frontend/components/others/crt_overlay.hpp"
#include "frontend/components/others/ui_kit.hpp"
#include "frontend/source/vehicle_ui_state.hpp"
#include "imgui.h"
#include "frontend/source/app_log.hpp"
#include "backend/mavlink/timesync.hpp"
#include "frontend/source/coord_format.hpp"
#include "lib/text.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

// ── Geometry ─────────────────────────────────────────────────────────────────

static constexpr float BTN_H       = 34.0f;
// Interlock and arm annunciators are identical slabs — sized for the longest
// caption either can show ("INTLK HIGH" at UI_SZ_BIG) so both stay uniform.
static constexpr float BTN_W_INTLK = 184.0f;
static constexpr float BTN_W_ARM   = 184.0f;
static constexpr float BTN_GAP     =  6.0f;
static constexpr float BTN_CLOSE   = 22.0f;   // × exit button

// Set by topbar_request_close(), taken by the next draw_topbar().
static bool s_close_pending = false;

// Beside the second way out of the disarm dialogs. MAV_CMD_COMPONENT_ARM_DISARM with
// 21196 in param2, which the vehicle obeys even in flight.
static constexpr char FORCE_DISARM_NOTE[] =
    "Stops the motors now, even in flight. An airborne aircraft will fall.";

void topbar_request_close() { s_close_pending = true; }

static constexpr float CELL_PAD    = 13.0f;   // horizontal padding inside a cell
static constexpr float LABEL_Y     = 10.0f;   // baseline row for the tiny label
static constexpr float VALUE_Y     = 28.0f;   // baseline row for the value

// Motor interlock, latched per vehicle.
//
// This is what the GCS last commanded with DO_AUX_FUNCTION, not something the
// vehicle reports back, so it has to be remembered per aircraft: one latch
// shared across a fleet would show a helicopter as INTLK HIGH because the quad
// beside it was armed that way, and the next click would send that aircraft the
// opposite of what the caption implies. See source/vehicle_ui_state.hpp.
static VehicleUiState<bool> s_interlock_state;

bool interlock_latched(VehicleId id)
{
    const VehicleId prev = ui_bound_vehicle();
    ui_bind_vehicle(id);
    const bool on = *s_interlock_state;
    ui_bind_vehicle(prev);
    return on;
}

void interlock_latch(VehicleId id, bool high)
{
    const VehicleId prev = ui_bound_vehicle();
    ui_bind_vehicle(id);
    *s_interlock_state = high;
    ui_bind_vehicle(prev);
}

// " #1 #3 #4", for batch-command confirmations and the log.
static std::string target_list(const std::vector<const FlightTarget*>& ts)
{
    std::string out;
    for (const FlightTarget* t : ts) {
        char b[16];
        snprintf(b, sizeof(b), " #%u", (unsigned)t->number);
        out += b;
    }
    return out;
}

// SWARM: INTERLOCK and ARM as two pairs of plain buttons acting on every
// checked vehicle. There is no single state to annunciate across a fleet —
// each card says whether its own vehicle is armed and latched — so each block
// splits into the two things that can be asked of the whole set.
static void draw_swarm_command_buttons(ImDrawList* dl, ImVec2 wp,
                                       float intlk_x0, float arm_x0, float btn_y,
                                       float intlk_w, float arm_w, float btn_h,
                                       const std::vector<FlightTarget>& targets)
{
    std::vector<const FlightTarget*> live;
    for (const FlightTarget& t : targets)
        if (t.vs && t.vs->has_heartbeat) live.push_back(&t);
    const bool any = !live.empty();

    constexpr float GAP     = 4.0f;
    constexpr float TEXT_SZ = 17.0f;

    // One half of a block: an outline that fills while hovered, like the
    // single-vehicle blocks do.
    auto half = [&](const char* id, float x, float w, const char* text, ImVec4 col) {
        ImGui::SetCursorPos({ x, btn_y });
        ImGui::InvisibleButton(id, { w, btn_h });
        const bool hov = ImGui::IsItemHovered();
        ui_status_block(dl, { wp.x + x, wp.y + btn_y }, { wp.x + x + w, wp.y + btn_y + btn_h },
                        text, any ? col : g_theme.col_no_link, !hov || !any, TEXT_SZ);
        if (hov && !any)
            ImGui::SetTooltip("No vehicles checked");
        return ImGui::IsItemClicked() && any;
    };

    const float iw = (intlk_w - GAP) * 0.5f;
    const float aw = (arm_w   - GAP) * 0.5f;

    // ── INTERLOCK ─────────────────────────────────────────────────────────────
    // Motor interlock is an ArduPilot auxiliary function; PX4 vehicles in the
    // set are skipped, and the log says which.
    for (int high = 1; high >= 0; --high) {
        const float x = high ? intlk_x0 : intlk_x0 + iw + GAP;
        if (!half(high ? "##sw_ilk_hi" : "##sw_ilk_lo", x, iw,
                  high ? "ILK HIGH" : "ILK LOW",
                  high ? g_theme.col_warning : g_theme.col_no_link_muted))
            continue;

        std::vector<const FlightTarget*> sent, skipped;
        const MavlinkSender::BatchRetry retry(live.size() > 1);
        const VehicleId prev = ui_bound_vehicle();
        for (const FlightTarget* t : live) {
            if (!firmware_profile(t->vs->autopilot).aux_functions().supported) {
                skipped.push_back(t);
                continue;
            }
            t->sender->do_aux_function(t->vs->sysid, t->vs->compid, 32,
                                       high ? 2 : 0);   // 2=HIGH, 0=LOW
            ui_bind_vehicle(t->id);
            *s_interlock_state = (high != 0);
            sent.push_back(t);
        }
        ui_bind_vehicle(prev);

        if (!sent.empty())
            gcs_log("interlock â %s â%s", high ? "HIGH" : "LOW",
                    target_list(sent).c_str());
        if (!skipped.empty())
            gcs_log("interlock not supported, skipped:%s", target_list(skipped).c_str());
    }

    // ── ARM / DISARM ──────────────────────────────────────────────────────────
    if (half("##sw_arm", arm_x0, aw, "ARM", g_theme.col_armed))
        ImGui::OpenPopup("##confirm_arm_swarm");
    if (half("##sw_disarm", arm_x0 + aw + GAP, aw, "DISARM", g_theme.accent))
        ImGui::OpenPopup("##confirm_disarm_swarm");

    // Every checked vehicle named in the question: arming a set is the one
    // command here where reaching one aircraft too many is not recoverable.
    const std::string who = target_list(live);
    char q_arm[160], q_disarm[160];
    snprintf(q_arm,    sizeof(q_arm),    "Arm%s?",    who.c_str());
    snprintf(q_disarm, sizeof(q_disarm), "Disarm%s?", who.c_str());

    const float popup_rx = wp.x + arm_x0 + arm_w;
    const float popup_ty = wp.y + btn_y + btn_h + 4.0f;

    ImGui::SetNextWindowPos({ popup_rx, popup_ty }, ImGuiCond_Always, { 1.0f, 0.0f });
    if (ui_confirm_popup("##confirm_arm_swarm", "ARM VEHICLES", q_arm,
                         "CONFIRM ARM", g_theme.btn_arm_base) == UiConfirm::Confirmed) {
        const MavlinkSender::BatchRetry retry(live.size() > 1);
        for (const FlightTarget* t : live) t->sender->arm(t->vs->sysid, t->vs->compid);
        gcs_log("arm command sent â%s", who.c_str());
    }

    ImGui::SetNextWindowPos({ popup_rx, popup_ty }, ImGuiCond_Always, { 1.0f, 0.0f });
    const UiConfirm disarm_answer =
        ui_confirm_popup("##confirm_disarm_swarm", "DISARM VEHICLES", q_disarm,
                         "CONFIRM DISARM", g_theme.btn_disarm_base, false,
                         "FORCE DISARM", FORCE_DISARM_NOTE, g_theme.btn_stop_base);
    if (disarm_answer == UiConfirm::Alternate) {
        const MavlinkSender::BatchRetry retry(live.size() > 1);
        for (const FlightTarget* t : live) t->sender->disarm(t->vs->sysid, t->vs->compid, true);
        gcs_log("FORCE DISARM sent \xe2\x86\x92%s", who.c_str());
    }
    if (disarm_answer == UiConfirm::Confirmed) {
        const MavlinkSender::BatchRetry retry(live.size() > 1);
        for (const FlightTarget* t : live) t->sender->disarm(t->vs->sysid, t->vs->compid);
        gcs_log("disarm command sent â%s", who.c_str());
    }
}

// ── Helpers ──────────────────────────────────────────────────────────────────

// The current mode's name (current_mode_name()), upper-cased as the bar's
// chrome is.
std::string mode_display_name(const VehicleState& vs)
{
    return text_upper(current_mode_name(vs));
}

static const char* link_status_text(LinkStatus s)
{
    switch (s) {
    case LinkStatus::Connected:  return "ONLINE";
    case LinkStatus::Connecting: return "SYNC";
    case LinkStatus::Timeout:    return "TIMEOUT";
    case LinkStatus::Error:      return "FAULT";
    default:                     return "OFFLINE";
    }
}

void draw_topbar(const VehicleState& vs,
                 const std::unordered_map<uint32_t, MessageStats>& /*stats*/,
                 uint64_t total_messages,
                 uint64_t total_bytes,
                 uint64_t parse_errors,
                 MavlinkSender* sender,
                 LinkStatus link_status,
                 bool* close_requested,
                 const std::vector<VehicleChip>& vehicles,
                 VehicleId  active,
                 VehicleId* selected_out,
                 const std::vector<FlightTarget>* swarm_targets)
{
    const ImGuiIO& io = ImGui::GetIO();

    ImGui::SetNextWindowPos ({ 0.0f, 0.0f },          ImGuiCond_Always);
    ImGui::SetNextWindowSize({ io.DisplaySize.x, TOPBAR_H }, ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ui_topbar_bg());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0.0f, 0.0f });
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,   { 8.0f, 0.0f });
    // It runs the width of the screen, so it stays square in both looks.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar    |
        ImGuiWindowFlags_NoResize      |
        ImGuiWindowFlags_NoMove        |
        ImGuiWindowFlags_NoScrollbar   |
        ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    const bool open = ImGui::Begin("##topbar", nullptr, flags);
    ImGui::PopStyleVar();   // the dialogs and tooltips opened in here are not square
    if (open) {
        ImDrawList*  dl  = ImGui::GetWindowDrawList();
        ImFont*      fu  = g_font_ui    ? g_font_ui    : ImGui::GetFont();
        ImFont*      fm  = g_font_micro ? g_font_micro : ImGui::GetFont();
        const ImVec2 wp  = ImGui::GetWindowPos();

        // Lined as the header strips are, under everything on the bar.
        crt_box_scanlines(dl, wp, { wp.x + io.DisplaySize.x, wp.y + TOPBAR_H },
                          ui_topbar_bg());

        // Bottom-edge seam between topbar and main panels
        dl->AddLine({ wp.x, wp.y + TOPBAR_H },
                    { wp.x + io.DisplaySize.x, wp.y + TOPBAR_H },
                    col32_panel_border(), PANEL_BORDER_THICKNESS);

        // ── Shared colors ─────────────────────────────────────────────────────
        const ImU32 C_LABEL = ui_col_label();
        const ImU32 C_VALUE = ui_col_value();
        const ImU32 C_TEXT  = ui_col_text();
        const ImU32 C_DIM   = ui_col(g_theme.col_no_link_muted);
        const ImU32 C_AMBER = ui_col_accent();
        const ImU32 C_ERROR = ui_col(g_theme.col_error);

        // ── Button area / right-hand annunciators ─────────────────────────────
        const float btn_y      = (TOPBAR_H - BTN_H) * 0.5f;
        const float arm_x0     = io.DisplaySize.x - BTN_W_ARM - 10.0f;
        const float intlk_x0   = arm_x0 - BTN_GAP - BTN_W_INTLK;

        // Vehicle uptime, read across the link by TIMESYNC rather than counted
        // here: this is the flight controller's own clock, the same one its
        // logs and its time_boot_ms fields are stamped with, so a time read off
        // this bar can be taken straight to a log. It survives the GCS
        // reconnecting and it restarts when the vehicle reboots, which is the
        // event that actually matters — a calibration that ends in a reboot
        // shows up here as the clock going back to zero.
        const bool linked = (link_status == LinkStatus::Connected);
        const bool have_boot_time = linked && vs.has_timesync;

        char clk_s[16];
        if (have_boot_time) {
            const int64_t boot_ns = timesync_monotonic_ns() + vs.time_offset_ns;
            snprintf(clk_s, sizeof(clk_s), "%s", text_hms(boot_ns / 1000000000).c_str());
        } else {
            // No exchange has completed, so there is no reading to show. A
            // zeroed clock would be a lie that ticks.
            snprintf(clk_s, sizeof(clk_s), "--:--:--");
        }

        const char*  clk_label = "TIME SINCE BOOT";
        const float  clk_w  = std::max(fu->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, clk_s).x,
                                       ui_tracked_width(fm, UI_SZ_MICRO, clk_label));
        const float  clk_x0 = intlk_x0 - BTN_GAP - clk_w - CELL_PAD * 2.0f;

        // ── Close (×) button — far left ───────────────────────────────────────
        const float close_x = 8.0f;
        const float close_y = (TOPBAR_H - BTN_CLOSE) * 0.5f;
        ImGui::SetCursorPos({ close_x, close_y });
        // The button and a quit asked for from outside (topbar_request_close)
        // take one path, so neither can skip the confirmation.
        const bool close_clicked = ui_solid_button("\xc3\x97##close", { BTN_CLOSE, BTN_CLOSE },
                                                   btn_stop_base(), btn_stop_hov());
        if (close_clicked || s_close_pending) {
            s_close_pending = false;
            const bool has_link = (link_status == LinkStatus::Connecting ||
                                   link_status == LinkStatus::Connected);
            if (has_link)
                ImGui::OpenPopup("##confirm_close");
            else
                *close_requested = true;
        }

        // Confirmation modal — centered on screen
        {
            const ImVec2 center = { io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f };
            ImGui::SetNextWindowPos(center, ImGuiCond_Always, { 0.5f, 0.5f });
            if (ui_confirm_popup("##confirm_close", "TERMINATE SESSION",
                                 "Link is active. Exit anyway?",
                                 "EXIT", g_theme.btn_stop_base,
                                 /*modal=*/true) == UiConfirm::Confirmed)
                *close_requested = true;
        }

        // ── Callsign chip ─────────────────────────────────────────────────────
        float x = close_x + BTN_CLOSE + 8.0f;
        {
            const float chip_h = 32.0f;
            const float chip_y = (TOPBAR_H - chip_h) * 0.5f;

            // Fleet's number for the vehicle on screen — the same "(2)" its
            // symbol carries on the map and its row carries in the switcher.
            // Looked up here rather than read off VehicleState: the number is
            // the GCS's own bookkeeping, not something the aircraft reports.
            uint32_t    chip_num  = 0;
            const char* chip_name = "";
            for (const auto& v : vehicles)
                if (v.id == active) { chip_num = v.number; chip_name = v.name; break; }

            // A name the operator gave it stands in for the sysid: it is what
            // they know the aircraft by, and the switcher still lists both.
            char id_s[48];
            if (vs.has_heartbeat && chip_num != 0 && chip_name[0])
                snprintf(id_s, sizeof(id_s), "(%u) %s", (unsigned)chip_num, chip_name);
            else if (vs.has_heartbeat && chip_num != 0)
                snprintf(id_s, sizeof(id_s), "(%u) SYS%d\xc2\xb7%d",
                         (unsigned)chip_num, (int)vs.sysid, (int)vs.compid);
            else if (vs.has_heartbeat)
                snprintf(id_s, sizeof(id_s), "SYS%d\xc2\xb7%d",
                         (int)vs.sysid, (int)vs.compid);
            else
                snprintf(id_s, sizeof(id_s), "NO A/C");

            const float name_w = ui_tracked_width(fu, 20.0f, "FBP", UI_TRACK * 1.4f);
            const float id_w   = ui_tracked_width(fm, UI_SZ_MICRO, id_s);
            const float chip_w = name_w + id_w + 26.0f;

            const ImVec2 c0 = { wp.x + x,          wp.y + chip_y };
            const ImVec2 c1 = { c0.x + chip_w,     c0.y + chip_h };

            // The chip is drawn straight onto the draw list, so it is not an
            // ImGui item and cannot be clicked. Submitting an InvisibleButton
            // over the same rectangle first gives it hit-testing without
            // changing a pixel of how it looks.
            const bool switchable = vehicles.size() > 1;
            ImGui::SetCursorScreenPos(c0);
            ImGui::InvisibleButton("##callsign", { chip_w, chip_h });
            const bool chip_hot = switchable && ImGui::IsItemHovered();
            if (switchable && ImGui::IsItemClicked())
                ImGui::OpenPopup("##vehicle_switch");

            dl->AddRectFilled(c0, c1, C_AMBER, ui_round_tile());
            if (chip_hot)
                dl->AddRect(c0, c1, ui_col(g_theme.col_active_text, 0.55f), ui_round_tile());

            const ImU32 on_amber = ui_col(g_theme.col_active_text);
            ui_tracked_text(dl, fu, 20.0f,
                            { c0.x + 9.0f, c0.y + (chip_h - 20.0f) * 0.5f - 1.0f },
                            on_amber, "FBP", UI_TRACK * 1.4f);
            ui_tracked_text(dl, fm, UI_SZ_MICRO,
                            { c0.x + 9.0f + name_w + 8.0f,
                              c0.y + (chip_h - UI_SZ_MICRO) * 0.5f },
                            ui_col(g_theme.col_active_text, 0.75f), id_s);

            // A caret only when there is somewhere to go. With one vehicle the
            // chip stays exactly what it has always been.
            if (switchable) {
                const float cx = c1.x - 9.0f, cy = c0.y + chip_h * 0.5f - 1.0f;
                dl->AddTriangleFilled({ cx - 4.0f, cy - 1.5f },
                                      { cx + 0.0f, cy + 3.0f },
                                      { cx + 4.0f, cy - 1.5f },
                                      ui_col(g_theme.col_active_text, 0.85f));
            }

            ui_push_dialog_style();
            if (ImGui::BeginPopup("##vehicle_switch",
                                  ImGuiWindowFlags_AlwaysAutoResize |
                                  ImGuiWindowFlags_NoTitleBar |
                                  ImGuiWindowFlags_NoMove))
            {
                ui_dialog_title("SELECT VEHICLE", 260.0f);

                for (const auto& v : vehicles) {
                    // The label alone cannot carry the identity here: two
                    // aircraft that both shipped as sysid 1 give two rows
                    // reading "SYS1", and ImGui derives an item's ID from its
                    // label — identical labels are one ID used twice, which is
                    // both an assertion and a row that highlights its twin.
                    // The link/sysid pair is unique by construction.
                    ImGui::PushID((int)v.id.link_id);
                    ImGui::PushID((int)v.id.sysid);

                    const bool is_active = (v.id == active);

                    // Two lines per row: who it is, and where it came from.
                    // Selectable spans both so the whole block is the target.
                    if (ImGui::Selectable("##veh", is_active,
                                          ImGuiSelectableFlags_None,
                                          { 0.0f, ui_vehicle_row_height() }) &&
                        selected_out)
                        *selected_out = v.id;
                    if (is_active) ImGui::SetItemDefaultFocus();

                    ui_vehicle_row(v, is_active, ImGui::GetItemRectMin(),
                                   ImGui::GetItemRectMax());

                    ImGui::PopID();
                    ImGui::PopID();
                }
                ImGui::EndPopup();
            }
            ui_pop_dialog_style();

            x += chip_w + 12.0f;
        }

        // ── Segmented telemetry cells ─────────────────────────────────────────
        // Each cell: tracked micro label over a 17 px value, 1 px rule on the
        // right. Collected first and drawn after, because what is drawn depends
        // on what fits: when the row is wider than the room before the clock,
        // whole cells go, least important first, and the rest close up in
        // their usual order. A value is never cut off part way through.
        //
        // `keep` ranks them — the lowest goes first. What the operator flies
        // on outlasts what they can read elsewhere: MODE, PWR and the link stay
        // longest; POSITION is on the map and RX in the MAVLINK tab, so they go
        // first.
        const float cells_clip_x = clk_x0 - 6.0f;
        dl->PushClipRect({ wp.x, wp.y }, { wp.x + cells_clip_x, wp.y + TOPBAR_H }, true);

        struct Cell {
            const char* label;
            std::string value;
            ImU32       label_col, value_col;
            int         keep;
        };
        std::vector<Cell> cells;
        cells.reserve(10);
        auto cell = [&](const char* label, const char* value,
                        ImU32 label_col, ImU32 value_col, int keep) {
            cells.push_back({ label, value, label_col, value_col, keep });
        };

        // DATALINK
        {
            char v[32];
            if (vs.has_heartbeat && total_bytes > 0)
                snprintf(v, sizeof(v), "%s \xc2\xb7 %llu", link_status_text(link_status),
                         (unsigned long long)total_messages);
            else
                snprintf(v, sizeof(v), "%s", link_status_text(link_status));
            const ImU32 vc = (link_status == LinkStatus::Connected) ? C_VALUE
                           : (link_status == LinkStatus::Connecting) ? C_AMBER
                           : (link_status == LinkStatus::Idle)       ? C_DIM
                                                                     : C_ERROR;
            cell("DATALINK", v, C_LABEL, vc, 7);
        }

        // GNSS
        {
            char v[48];
            if (vs.has_gps_raw)
                snprintf(v, sizeof(v), "FIX %d \xc2\xb7 SAT %d \xc2\xb7 H%.1f",
                         (int)vs.gps_fix_type, (int)vs.satellites_vis, (double)vs.hdop);
            else
                snprintf(v, sizeof(v), "NO FIX");
            cell("GNSS", v, C_LABEL, vs.has_gps_raw ? C_VALUE : C_DIM, 4);
        }

        // POSITION
        {
            char v[48];
            if (vs.has_global_pos)
                snprintf(v, sizeof(v), "%s", format_lat_lon(vs.lat, vs.lon, 5).c_str());
            else
                snprintf(v, sizeof(v), "-- / --");
            cell("POSITION", v, C_LABEL, vs.has_global_pos ? C_TEXT : C_DIM, 2);
        }

        // ALT AGL
        {
            char v[24];
            if (vs.has_global_pos) snprintf(v, sizeof(v), "%.1f m", (double)vs.alt_rel);
            else                   snprintf(v, sizeof(v), "--");
            cell("ALT AGL", v, C_LABEL, vs.has_global_pos ? C_TEXT : C_DIM, 6);
        }

        // SPEED
        {
            char v[32];
            // PX4 sends airspeed as NaN when no airspeed sensor feeds it —
            // every multicopter — and says so on purpose rather than
            // passing off an estimate. Shown as a dash, not "nan".
            if (vs.has_vfr && std::isfinite(vs.airspeed))
                snprintf(v, sizeof(v), "A%.1f \xc2\xb7 G%.1f",
                         (double)vs.airspeed, (double)vs.groundspeed);
            else if (vs.has_vfr)
                snprintf(v, sizeof(v), "A-- \xc2\xb7 G%.1f", (double)vs.groundspeed);
            else
                snprintf(v, sizeof(v), "--");
            cell("SPEED m/s", v, C_LABEL, vs.has_vfr ? C_TEXT : C_DIM, 5);
        }

        // HDG
        {
            char v[16];
            if (vs.has_vfr) snprintf(v, sizeof(v), "%03d\xc2\xb0", (int)vs.heading);
            else            snprintf(v, sizeof(v), "---");
            cell("HDG", v, C_LABEL, vs.has_vfr ? C_TEXT : C_DIM, 3);
        }

        // PWR
        {
            char  v[32] = "--";
            float frac  = 1.0f;
            if (vs.has_sys_status) {
                if (vs.battery_remaining >= 0) {
                    frac = vs.battery_remaining / 100.0f;
                    snprintf(v, sizeof(v), "%.2fV \xc2\xb7 %d%%",
                             (double)vs.voltage_V, (int)vs.battery_remaining);
                } else {
                    snprintf(v, sizeof(v), "%.2fV", (double)vs.voltage_V);
                }
            }
            const ImU32 vc = vs.has_sys_status
                             ? ImGui::ColorConvertFloat4ToU32(col_battery(frac)) : C_DIM;
            cell("PWR", v, C_LABEL, vc, 8);
        }

        // MODE
        const std::string mode_txt = vs.has_heartbeat ? mode_display_name(vs)
                                                      : std::string("--");
        cell("MODE", mode_txt.c_str(),
             C_LABEL, vs.has_heartbeat ? C_AMBER : C_DIM, 9);

        // LINK DATA / parse errors
        {
            char v[48];
            if (total_bytes >= 1024)
                snprintf(v, sizeof(v), "%.1f kB", total_bytes / 1024.0);
            else
                snprintf(v, sizeof(v), "%llu B", (unsigned long long)total_bytes);
            cell("RX", v, C_LABEL, C_LABEL, 1);

            if (parse_errors > 0) {
                char e[24];
                snprintf(e, sizeof(e), "%llu", (unsigned long long)parse_errors);
                cell("ERR", e, C_ERROR, C_ERROR, 7);
            }
        }

        // Widths: the widest each cell has been. A value that gains a digit —
        // the message count, RX rolling over into kB — must not shuffle the row
        // or flick a neighbour in and out at the edge.
        static std::unordered_map<std::string, float> s_cell_w;
        std::vector<float> widths(cells.size());
        float total = 0.0f;
        for (size_t i = 0; i < cells.size(); ++i) {
            const float lw = ui_tracked_width(fm, UI_SZ_MICRO, cells[i].label);
            const float vw = fu->CalcTextSizeA(17.0f, FLT_MAX, 0.0f,
                                               cells[i].value.c_str()).x;
            float& w = s_cell_w[cells[i].label];
            w = std::max(w, std::max(lw, vw) + CELL_PAD * 2.0f);
            widths[i] = w;
            total    += w;
        }

        // Drop the least important until the row fits.
        std::vector<bool> shown(cells.size(), true);
        const float room = cells_clip_x - x;
        while (total > room) {
            int drop = -1;
            for (size_t i = 0; i < cells.size(); ++i)
                if (shown[i] && (drop < 0 || cells[i].keep < cells[drop].keep))
                    drop = (int)i;
            if (drop < 0) break;
            shown[drop] = false;
            total -= widths[drop];
        }

        for (size_t i = 0; i < cells.size(); ++i) {
            if (!shown[i]) continue;
            const Cell& c  = cells[i];
            const float cw = widths[i];
            ui_tracked_text(dl, fm, UI_SZ_MICRO,
                            { wp.x + x + CELL_PAD, wp.y + LABEL_Y }, c.label_col, c.label);
            dl->AddText(fu, 17.0f,
                        { wp.x + x + CELL_PAD, wp.y + VALUE_Y }, c.value_col,
                        c.value.c_str());

            // right-hand rule
            dl->AddLine({ wp.x + x + cw, wp.y + 9.0f },
                        { wp.x + x + cw, wp.y + TOPBAR_H - 9.0f },
                        ui_col(g_theme.separator, 0.75f), 1.0f);
            x += cw;
        }

        dl->PopClipRect();

        // ── Vehicle uptime ────────────────────────────────────────────────────
        {
            ui_tracked_text(dl, fm, UI_SZ_MICRO,
                            { wp.x + clk_x0 + CELL_PAD, wp.y + LABEL_Y },
                            C_LABEL, clk_label);
            dl->AddText(fu, 17.0f, { wp.x + clk_x0 + CELL_PAD, wp.y + VALUE_Y },
                        have_boot_time ? C_VALUE : C_DIM, clk_s);
        }

        // ── ARM / DISARM / INTERLOCK ─────────────────────────────────────────
        if (swarm_targets) {
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,   ui_round_control());
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, FRAME_BORDER_NORMAL);
            draw_swarm_command_buttons(dl, wp, intlk_x0, arm_x0, btn_y,
                                       BTN_W_INTLK, BTN_W_ARM, BTN_H, *swarm_targets);
            ImGui::PopStyleVar(2);
        } else if (sender) {
            const bool    connected = vs.has_heartbeat;
            const uint8_t tsys     = connected ? vs.sysid  : 1;
            const uint8_t tcomp    = connected ? vs.compid : 1;

            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,   ui_round_control());
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, FRAME_BORDER_NORMAL);

            // ── INTERLOCK annunciator ─────────────────────────────────────────
            //
            // Motor interlock is an ArduPilot auxiliary function, reached
            // through MAV_CMD_DO_AUX_FUNCTION, which PX4 does not implement.
            // The latch below is the reason this has to be gated rather than
            // merely left to fail: it flips on the click regardless of what the
            // vehicle did, so on PX4 the chip would read INTLK HIGH about a
            // state that was never set — a safety-relevant caption asserting
            // something untrue.
            const Capability aux_cap =
                firmware_profile(connected ? vs.autopilot : MAV_AUTOPILOT_GENERIC)
                    .aux_functions();

            ImGui::SetCursorPos({ intlk_x0, btn_y });
            ImGui::InvisibleButton("##ilkbtn", { BTN_W_INTLK, BTN_H });
            const bool ilk_hovered = ImGui::IsItemHovered();
            {
                const ImVec2 i0 = { wp.x + intlk_x0,    wp.y + btn_y };
                const ImVec2 i1 = { i0.x + BTN_W_INTLK, i0.y + BTN_H };
                if (!aux_cap.supported)
                    ui_status_block(dl, i0, i1, "INTLK N/A", g_theme.col_no_link, true);
                else if ((*s_interlock_state))
                    ui_status_block(dl, i0, i1, "INTLK HIGH", g_theme.col_warning, false);
                else
                    ui_status_block(dl, i0, i1, "INTLK LOW", g_theme.col_no_link,
                                    !ilk_hovered);
            }
            if (ilk_hovered && !aux_cap.supported && aux_cap.reason)
                ImGui::SetTooltip("%s", aux_cap.reason);
            if (ImGui::IsItemClicked() && aux_cap.supported) {
                (*s_interlock_state) = !(*s_interlock_state);
                if (connected) {
                    sender->do_aux_function(tsys, tcomp, 32,
                                            (*s_interlock_state) ? 2 : 0); // 2=HIGH, 0=LOW
                    gcs_log("interlock \xe2\x86\x92 %s", (*s_interlock_state) ? "HIGH" : "LOW");
                }
            }

            // ── ARM / DISARM annunciator ──────────────────────────────────────
            ImGui::SetCursorPos({ arm_x0, btn_y });
            ImGui::BeginDisabled(!connected);
            ImGui::InvisibleButton("##armbtn", { BTN_W_ARM, BTN_H });
            const bool arm_hovered = ImGui::IsItemHovered();
            const bool arm_clicked = ImGui::IsItemClicked();
            {
                const ImVec2 a0 = { wp.x + arm_x0,           wp.y + btn_y };
                const ImVec2 a1 = { a0.x + BTN_W_ARM,        a0.y + BTN_H };
                if (!connected) {
                    ui_status_block(dl, a0, a1, "NO LINK", g_theme.col_no_link, true);
                } else if (vs.armed) {
                    ImVec4 red = g_theme.col_armed;
                    if (arm_hovered) { red.x = std::min(1.0f, red.x * 1.12f); }
                    ui_status_block(dl, a0, a1, "ARMED", red, false);
                } else {
                    ImVec4 amber = g_theme.accent;
                    ui_status_block(dl, a0, a1, "DISARMED", amber, !arm_hovered);
                }
            }
            if (arm_clicked) {
                if (vs.armed) ImGui::OpenPopup("##confirm_disarm");
                else          ImGui::OpenPopup("##confirm_arm");
            }
            ImGui::EndDisabled();

            ImGui::PopStyleVar(2);

            // ── Confirmation popups (anchored below the ARM/DISARM block) ────
            const float popup_rx = wp.x + arm_x0 + BTN_W_ARM;
            const float popup_ty = wp.y + btn_y + BTN_H + 4.0f;

            ImGui::SetNextWindowPos({ popup_rx, popup_ty }, ImGuiCond_Always,
                                    { 1.0f, 0.0f }); // right-align to button edge
            if (ui_confirm_popup("##confirm_arm", "ARM VEHICLE",
                                 "Arm the vehicle?",
                                 "CONFIRM ARM", g_theme.btn_arm_base)
                    == UiConfirm::Confirmed) {
                sender->arm(tsys, tcomp);
                gcs_log("arm command sent");
            }

            ImGui::SetNextWindowPos({ popup_rx, popup_ty }, ImGuiCond_Always,
                                    { 1.0f, 0.0f });
            const UiConfirm disarm_answer =
                ui_confirm_popup("##confirm_disarm", "DISARM VEHICLE",
                                 "Disarm the vehicle?",
                                 "CONFIRM DISARM", g_theme.btn_disarm_base, false,
                                 "FORCE DISARM", FORCE_DISARM_NOTE, g_theme.btn_stop_base);
            if (disarm_answer == UiConfirm::Alternate) {
                sender->disarm(tsys, tcomp, true);
                gcs_log("FORCE DISARM sent");
            } else if (disarm_answer == UiConfirm::Confirmed) {
                sender->disarm(tsys, tcomp);
                gcs_log("disarm command sent");
            }
        }
    }
    ImGui::End();

    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}
