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


#include "frontend/elements/sidebar_left.hpp"
#include "frontend/components/others/sidebar_themes.hpp"
#include "frontend/source/layout.hpp"
#include "frontend/components/others/ui_kit.hpp"
#include "imgui.h"
#include "frontend/components/sidebar_left/sidebar_internal.hpp"

void draw_sidebar_left(MavlinkSender* sender, const VehicleState* vs,
                       ConnectionRequest* conn_out, LinkStatus link_status,
                       const std::unordered_map<std::string, ParamEntry>* params,
                       AppSettings* settings,
                       const std::unordered_map<uint32_t, MessageStats>* msg_stats,
                       const std::unordered_map<uint32_t, MessageStats>* tx_stats,
                       const std::unordered_map<uint32_t, mavlink_message_t>* tx_last,
                       uint64_t total_messages,
                       uint64_t total_bytes,
                       uint64_t parse_errors,
                       const std::vector<LinkInfo>& links,
                       const std::vector<VehicleChip>& vehicles,
                       VehicleId active_vehicle,
                       MissionPickState* pick)
{
    const GcsLayout l = GcsLayout::compute();

    ImVec2 pos = { l.left_x, l.top }, size = { l.left_w, l.total_h };
    ui_panel_inset(pos, size);
    ImGui::SetNextWindowPos (pos,  ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, bg_sidebar_left());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,  { 6.0f, 8.0f });
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,    { 4.0f, 4.0f });
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,  ui_round_control());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, ui_round_panel());

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar          |
        ImGuiWindowFlags_NoResize            |
        ImGuiWindowFlags_NoMove              |
        ImGuiWindowFlags_NoScrollbar         |
        ImGuiWindowFlags_NoScrollWithMouse;

    if (!ImGui::Begin("##sidebar_left", nullptr, flags)) {
        ImGui::End();
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor();
        return;
    }

    // Right-edge border line (seam between sidebar and center panel)
    if (!ui_rounded()) {
        ImDrawList*  dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        dl->AddLine({ wp.x + l.left_w, wp.y }, { wp.x + l.left_w, wp.y + l.total_h },
                    col32_panel_border(), PANEL_BORDER_THICKNESS);
    }

    // Tab identity, so the dispatch below never drifts when the grid changes.
    enum class Tab { Connection, Flight, Mavlink, Params, Mission, Rc,
                     Sensors, Settings };
    static Tab selected = Tab::Connection;

    // ── Station header + tab grid (2-column) ──────────────────────────────────
    ui_panel_header("CONTROL STATION");

    {
        struct TabDef { const char* label; Tab id; };
        // Filled row by row, so each line below is one row: left tab, right tab.
        static const TabDef tabs[] = {
            { "CONNECTION", Tab::Connection }, { "PARAMS",   Tab::Params   },
            { "FLIGHT",     Tab::Flight     }, { "SENSORS",  Tab::Sensors  },
            { "MISSION",    Tab::Mission    }, { "RADIO",    Tab::Rc       },
            { "MAVLINK",    Tab::Mavlink    }, { "SETTINGS", Tab::Settings },
        };
        constexpr int TAB_COUNT = (int)(sizeof(tabs) / sizeof(tabs[0]));

        const float gap   = ui_rounded() ? 4.0f : 2.0f;
        const float btn_w = (ImGui::GetContentRegionAvail().x - gap) * 0.5f;

        for (int i = 0; i < TAB_COUNT; ++i) {
            if (i % 2 == 1) ImGui::SameLine(0, gap);
            if (ui_tab_button(tabs[i].label, { btn_w, 28.0f }, selected == tabs[i].id))
                selected = tabs[i].id;
        }
    }

    // A map click armed by the mission tab, or its EDIT, outlives the tab only
    // to confuse: nothing would consume the click, and the map would keep
    // swallowing presses meant for panning. Leaving the tab ends both.
    if (pick && selected != Tab::Mission) {
        pick->add_command  = 0;
        pick->drag_edit    = false;
        pick->fence_edit   = false;
        pick->cancel_fence_draw();
    }

    // ── Dispatch to per-tab panels ────────────────────────────────────────────
    switch (selected) {
    case Tab::Connection: draw_tab_connection(sender, vs, conn_out, link_status,
                                              settings, links, vehicles,
                                              active_vehicle);                      break;
    case Tab::Flight:     draw_tab_flight(sender, vs);                              break;
    case Tab::Mavlink:    draw_tab_mavlink(sender, vs, msg_stats, tx_stats, tx_last,
                                           total_messages,
                                           total_bytes, parse_errors);              break;
    case Tab::Params:     draw_tab_params(sender, vs, params);                      break;
    case Tab::Mission:    draw_tab_mission(sender, vs, pick);                       break;
    case Tab::Rc:         draw_tab_rc(sender, vs, params);                          break;
    case Tab::Sensors:    draw_tab_sensors(sender, vs, params);                     break;
    case Tab::Settings:   draw_tab_themes(settings, vehicles);                                break;
    }

    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor();
}
