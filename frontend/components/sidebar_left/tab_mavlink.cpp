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


#include "frontend/components/sidebar_left/sidebar_internal.hpp"
#include "frontend/source/vehicle_ui_state.hpp"
#include "frontend/components/others/sidebar_themes.hpp"
#include "frontend/components/sidebar_left/mavlink_display_generated.hpp"
#include "imgui.h"
#include <cstdio>
#include <vector>
#include <algorithm>
#include <unordered_map>
#include <cstdint>

// The inspector's selection follows the vehicle: a message ID selected on one
// aircraft need not be a message the next one sends at all, and the field list
// beneath it would be describing a row that is no longer there. The request
// form below it is a scratchpad and stays where the operator left it.
//
// Received and sent traffic are two lists with a selection each, so flipping
// between them to compare a command with its answer keeps both rows picked.
struct MavlinkTabState {
    bool     show_tx     = false;
    uint32_t selected_rx = UINT32_MAX;
    uint32_t selected_tx = UINT32_MAX;
    uint32_t prev_sel    = UINT32_MAX;   // detect received-selection changes

    uint32_t& selected() { return show_tx ? selected_tx : selected_rx; }
};

static uint64_t total_count(const std::unordered_map<uint32_t, MessageStats>* stats)
{
    uint64_t n = 0;
    if (stats) for (const auto& [id, st] : *stats) n += st.count;
    return n;
}
static VehicleUiState<MavlinkTabState> s_state;

// Every name heard in one of the NAMED_VALUE_* messages, where the last message alone would
// show whichever name happened to come last.
static void draw_named_values(uint32_t msgid, const NamedValues& values)
{
    if (!ImGui::BeginTable("##named", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg)) return;
    ImGui::TableSetupColumn("Name",  ImGuiTableColumnFlags_WidthFixed, 96.0f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Hz",    ImGuiTableColumnFlags_WidthFixed, 40.0f);
    ImGui::TableHeadersRow();
    for (const auto& [key, v] : values.all()) {
        if (key.first != msgid) continue;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::PushStyleColor(ImGuiCol_Text, accent_col());
        ImGui::TextUnformatted(key.second.c_str());
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("count %llu   sent %.1f s after boot",
                              (unsigned long long)v.stats.count, v.time_boot_ms / 1000.0);

        ImGui::TableSetColumnIndex(1);
        ImGui::PushStyleColor(ImGuiCol_Text, col_data());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(v.text().c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();

        ImGui::TableSetColumnIndex(2);
        const double hz = v.stats.effective_rate_hz();
        if (hz >= 0.05) ImGui::TextColored(col_data(), "%.1f", hz);
        else            ImGui::TextDisabled("--");
    }
    ImGui::EndTable();
}

static int      s_req_msg_id   = 0;
static float    s_req_hz       = 4.0f;

void draw_tab_mavlink(MavlinkSender* sender,
                      const VehicleState* vs,
                      const std::unordered_map<uint32_t, MessageStats>* rx_stats,
                      const std::unordered_map<uint32_t, MessageStats>* tx_stats,
                      const std::unordered_map<uint32_t, mavlink_message_t>* tx_last,
                      uint64_t total_messages,
                      uint64_t total_bytes,
                      uint64_t parse_errors)
{
    ImGui::Spacing();
    ImGui::TextColored(accent_col(), "MAVLINK");
    themed_sep();
    ImGui::Spacing();

    const uint64_t total_sent = total_count(tx_stats);

    // ── Summary line ──────────────────────────────────────────────────────────
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 6.0f, 2.0f });
    ImGui::TextColored(accent_col(), "rx");  ImGui::SameLine(0, 4);
    ImGui::TextColored(col_data(), "%llu", (unsigned long long)total_messages);
    ImGui::SameLine(0, 10);
    ImGui::TextColored(accent_col(), "tx");  ImGui::SameLine(0, 4);
    ImGui::TextColored(col_data(), "%llu", (unsigned long long)total_sent);
    ImGui::SameLine(0, 10);
    ImGui::TextColored(accent_col(), "bytes"); ImGui::SameLine(0, 4);
    ImGui::TextColored(col_data(), "%llu", (unsigned long long)total_bytes);
    if (parse_errors > 0) {
        ImGui::SameLine(0, 10);
        ImGui::TextColored(col_error(), "err:%llu", (unsigned long long)parse_errors);
    }
    ImGui::PopStyleVar();
    ImGui::Spacing();

    // ── RECEIVED / SENT ───────────────────────────────────────────────────────
    {
        const float w2 = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
        if (ui_tab_button("RECEIVED###mav_rx", { w2, 22.0f }, !s_state->show_tx))
            s_state->show_tx = false;
        ImGui::SameLine(0, 4);
        if (ui_tab_button("SENT###mav_tx", { w2, 22.0f }, s_state->show_tx))
            s_state->show_tx = true;
    }
    ImGui::Spacing();

    const bool tx = s_state->show_tx;
    const std::unordered_map<uint32_t, MessageStats>* stats = tx ? tx_stats : rx_stats;
    uint32_t& selected_id = s_state->selected();

    if (!stats || stats->empty()) {
        ImGui::TextDisabled(tx ? "No messages sent." : "No messages received.");
        // Still show request panel even with no traffic
    }

    // ── Layout: table | detail | request ─────────────────────────────────────
    constexpr float REQ_H  = 52.0f;
    const float     avail  = ImGui::GetContentRegionAvail().y;
    const float     gap    = ImGui::GetStyle().ItemSpacing.y;
    const float     tbl_h  = (avail - REQ_H - gap * 3.0f) * 0.55f;
    const float     det_h  = avail - REQ_H - tbl_h - gap * 3.0f;

    // ── Message table ─────────────────────────────────────────────────────────
    if (stats && !stats->empty()) {
        struct Row { uint32_t id; double hz; uint64_t count; };
        std::vector<Row> rows;
        rows.reserve(stats->size());
        for (const auto& [id, s] : *stats)
            rows.push_back({ id, s.effective_rate_hz(), s.count });
        std::sort(rows.begin(), rows.end(),
                  [](const Row& a, const Row& b) { return a.id < b.id; });

        ImGui::PushStyleColor(ImGuiCol_ChildBg,  bg_child_dark());
        ImGui::PushStyleVar  (ImGuiStyleVar_FrameRounding,   ui_round_control());
        ImGui::PushStyleVar  (ImGuiStyleVar_FrameBorderSize, FRAME_BORDER_NORMAL);
        ImGui::PushStyleColor(ImGuiCol_Border,   col_separator());

        if (ImGui::BeginTable("##mavtbl", 3,
                ImGuiTableFlags_Borders     |
                ImGuiTableFlags_RowBg       |
                ImGuiTableFlags_ScrollY     |
                ImGuiTableFlags_SizingFixedFit,
                { -1.0f, tbl_h }))
        {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("ID",   ImGuiTableColumnFlags_WidthFixed,   36.0f);
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Hz",   ImGuiTableColumnFlags_WidthFixed,   48.0f);
            ImGui::TableHeadersRow();

            for (const Row& r : rows) {
                ImGui::TableNextRow();
                const bool selected = (r.id == selected_id);

                ImGui::TableSetColumnIndex(0);
                ImGui::PushID((int)r.id);
                char id_str[8];
                snprintf(id_str, sizeof(id_str), "%u", r.id);
                if (ImGui::Selectable(id_str, selected,
                        ImGuiSelectableFlags_SpanAllColumns |
                        ImGuiSelectableFlags_AllowOverlap,
                        { 0.0f, 0.0f }))
                    selected_id = selected ? UINT32_MAX : r.id;
                const bool row_hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal);
                ImGui::PopID();

                ImGui::TableSetColumnIndex(1);
                const char* name = mavlink_display_name(r.id);
                if (name)
                    ImGui::TextColored(col_data(), "%s", name);
                else {
                    char fallback[16];
                    snprintf(fallback, sizeof(fallback), "MSG_%u", r.id);
                    ImGui::TextDisabled("%s", fallback);
                }

                ImGui::TableSetColumnIndex(2);
                if (r.hz >= 0.05)
                    ImGui::TextColored(col_data(), "%.1f", r.hz);
                else
                    ImGui::TextDisabled("--");

                if (row_hovered) {
                    ImGui::BeginTooltip();
                    ImGui::TextColored(accent_col(), "%s", name ? name : id_str);
                    ImGui::TextDisabled("id %u   count %llu",
                        r.id, (unsigned long long)r.count);
                    ImGui::EndTooltip();
                }
            }
            ImGui::EndTable();
        }

        ImGui::PopStyleColor(); // Border
        ImGui::PopStyleVar(2);  // FrameRounding, FrameBorderSize
        ImGui::PopStyleColor(); // ChildBg
    }

    // Sync req ID when the received selection changes: a sent message is not
    // one the vehicle can be asked to stream.
    if (s_state->selected_rx != s_state->prev_sel) {
        if (s_state->selected_rx != UINT32_MAX)
            s_req_msg_id = (int)s_state->selected_rx;
        s_state->prev_sel = s_state->selected_rx;
    }

    // ── Detail panel ──────────────────────────────────────────────────────────
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, bg_child_darker());
    if (ImGui::BeginChild("##mavdetail", { -1.0f, det_h }, false)) {

        if (selected_id == UINT32_MAX) {
            ImGui::TextDisabled("Select a message to inspect.");
        } else {
            const char* dname = mavlink_display_name(selected_id);
            if (dname) {
                ImGui::TextColored(accent_col(), "%s", dname);
                ImGui::SameLine(0, 6);
                ImGui::TextDisabled("(#%u)", selected_id);
            } else {
                ImGui::TextColored(accent_col(), "MSG_%u", selected_id);
            }

            if (stats) {
                auto it = stats->find(selected_id);
                if (it != stats->end()) {
                    ImGui::SameLine(0, 10);
                    ImGui::TextDisabled("%llu msgs  %.1f Hz",
                        (unsigned long long)it->second.count,
                        it->second.effective_rate_hz());
                }
            }

            ImGui::PushStyleColor(ImGuiCol_Separator, col_separator());
            ImGui::Separator();
            ImGui::PopStyleColor();
            ImGui::Spacing();

            const std::unordered_map<uint32_t, mavlink_message_t>* last =
                tx ? tx_last : (vs ? &vs->last_messages : nullptr);
            if (last) {
                auto it = last->find(selected_id);
                if (it != last->end()) {
                    if (tx)
                        ImGui::TextDisabled("last sent as %u/%u  seq %u",
                            it->second.sysid, it->second.compid, it->second.seq);
                    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 4.0f, 2.0f });
                    if (!tx && is_named_value(selected_id))
                        draw_named_values(selected_id, vs->named_values);
                    else
                        mavlink_display_draw(selected_id, it->second);
                    ImGui::PopStyleVar();
                } else {
                    ImGui::TextDisabled(tx ? "Nothing sent yet." : "No data received yet.");
                }
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(); // ChildBg

    // ── Request message panel ─────────────────────────────────────────────────
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, bg_child_dark());
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,   ui_round_control());
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, FRAME_BORDER_NORMAL);
    ImGui::PushStyleColor(ImGuiCol_Border, col_border_form());
    if (ImGui::BeginChild("##mavreq", { -1.0f, REQ_H }, true)) {

        const bool can_send = (sender != nullptr) &&
                              (vs != nullptr)     &&
                              (vs->sysid != 0);

        // Row 1: label
        ImGui::TextColored(accent_col(), "REQUEST MESSAGE");

        // Row 2: ID input | Hz input | button
        ImGui::SetNextItemWidth(58.0f);
        ImGui::InputInt("##req_id", &s_req_msg_id, 0, 0);
        if (s_req_msg_id < 0)   s_req_msg_id = 0;
        if (s_req_msg_id > 16777215) s_req_msg_id = 16777215; // 24-bit MAVLink msg ID max

        ImGui::SameLine(0, 4);
        ImGui::TextDisabled("ID");

        ImGui::SameLine(0, 8);
        ImGui::SetNextItemWidth(46.0f);
        ImGui::InputFloat("##req_hz", &s_req_hz, 0.f, 0.f, "%.1f");

        ImGui::SameLine(0, 4);
        ImGui::TextDisabled("Hz");

        ImGui::SameLine(0, 8);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ui_round_control());
        if (!can_send) ImGui::BeginDisabled();
        if (ui_grid_button("SEND##mavreq", { -1.0f, 0.0f })) {
            // Convert Hz to interval_us:
            //   hz > 0  → interval_us = 1 000 000 / hz
            //   hz == 0 → interval_us = 0  (autopilot default rate)
            //   hz < 0  → interval_us = -1 (disable)
            int32_t interval_us;
            if (s_req_hz > 0.f)
                interval_us = (int32_t)(1e6f / s_req_hz);
            else if (s_req_hz == 0.f)
                interval_us = 0;
            else
                interval_us = -1;

            sender->request_message_interval(
                vs->sysid, vs->compid,
                (uint32_t)s_req_msg_id, interval_us);
        }
        if (!can_send) ImGui::EndDisabled();
        ImGui::PopStyleVar(); // FrameRounding

        if (!can_send) {
            ImGui::SameLine(0, 6);
            ImGui::TextDisabled("(no link)");
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(); // Border
    ImGui::PopStyleVar(2);  // FrameRounding, FrameBorderSize
    ImGui::PopStyleColor(); // ChildBg
}
