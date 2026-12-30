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


#include "frontend/components/others/sidebar_themes.hpp"
#include "frontend/source/theme.hpp"
#include "frontend/components/others/text_render.hpp"
#include "frontend/components/others/ui_kit.hpp"
#include "frontend/source/settings.hpp"
#include "frontend/source/terrain.hpp"
#include "frontend/source/terrain_clearance.hpp"
#include "frontend/source/audio.hpp"
#include "frontend/components/map/map_view.hpp"
#include "frontend/components/others/mcp_approval.hpp"
#include "backend/mcp/mcp_server.hpp"
#include "backend/mavlink/sender/sender.hpp"
#include "backend/mavlink/tlog.hpp"
#include "frontend/components/others/file_dialog.hpp"
#include "frontend/source/cache_dir.hpp"
#include "frontend/source/offline_maps.hpp"
#include "frontend/source/gpu_info.hpp"
#include "frontend/source/video_options.hpp"
#include "backend/vehicle/vehicle.hpp"
#include "frontend/source/app_log.hpp"
#include "imgui.h"
#include "lib/text.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

// ── Theme cards ───────────────────────────────────────────────────────────────
//
// Each card is drawn in the theme it names — its own panel, accent and status
// colours — so the picker shows what you would get rather than a word for it.
// The ring around it is in the *current* theme's accent, so selection reads
// the same whichever card it lands on.

static constexpr float CARD_H   = 56.0f;
static constexpr float CARD_GAP = 4.0f;

static bool theme_card(const std::string& name, const ThemeVars& t,
                       bool active, bool edited, bool builtin, ImVec2 size)
{
    ImGui::PushID(name.c_str());
    const bool hit = ImGui::InvisibleButton("##card", size);
    const bool hov = ImGui::IsItemHovered();
    ImGui::PopID();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetItemRectMin();
    const ImVec2 p1 = ImGui::GetItemRectMax();

    const float rnd = ui_round_tile();
    dl->AddRectFilled(p0, p1, ui_col(t.bg_panel), rnd);
    if (ui_rounded()) {
        // No accent bar along the top: 4 px of it cannot follow the corners.
        dl->AddRectFilled(p0, { p1.x, p0.y + 22.0f }, ui_col(t.bg_child_dark), rnd,
                          ImDrawFlags_RoundCornersTop);
    } else {
        dl->AddRectFilled({ p0.x, p0.y + 4.0f }, { p1.x, p0.y + 22.0f }, ui_col(t.bg_child_dark));
        dl->AddRectFilled(p0, { p1.x, p0.y + 4.0f }, ui_col(t.accent));
    }

    // EDITED sits top-right, and the name is clipped short of it.
    float name_right = p1.x - 8.0f;
    if (edited) {
        const char* tag = "EDITED";
        const float w = ui_tracked_width(g_font_micro, UI_SZ_MICRO, tag);
        ui_tracked_text(dl, g_font_micro, UI_SZ_MICRO, { p1.x - 8.0f - w, p0.y + 7.0f },
                        ui_col(g_theme.col_warning), tag);
        name_right -= w + 8.0f;
    }

    const std::string upper = text_upper(name);
    dl->PushClipRect({ p0.x + 8.0f, p0.y }, { name_right, p1.y }, true);
    ui_tracked_text(dl, g_font_micro, UI_SZ_MICRO, { p0.x + 8.0f, p0.y + 7.0f },
                    ui_col(t.accent), upper.c_str());
    dl->PopClipRect();

    // Status colours as the theme uses them: data, ok, warning, error.
    const ImVec4 chips[] = { t.col_data, t.col_ok, t.col_warning, t.col_error };
    for (int i = 0; i < 4; ++i) {
        const ImVec2 c0 = { p0.x + 8.0f + i * 14.0f, p1.y - 20.0f };
        dl->AddRectFilled(c0, { c0.x + 10.0f, c0.y + 10.0f }, ui_col(chips[i]),
                          ui_rounded() ? 5.0f : 0.0f);
    }

    const char* kind = builtin ? "BUILT-IN" : "CUSTOM";
    const float kw = ui_tracked_width(g_font_micro, UI_SZ_MICRO, kind);
    ui_tracked_text(dl, g_font_micro, UI_SZ_MICRO, { p1.x - 8.0f - kw, p1.y - 22.0f },
                    ui_col(t.col_log), kind);

    if (active)
        dl->AddRect(p0, p1, ui_col(g_theme.accent), rnd, 0, 2.0f);
    else
        dl->AddRect(p0, p1, hov ? ui_col(g_theme.accent, 0.6f) : ui_col_seam(), rnd);

    if (hov)
        ImGui::SetTooltip(builtin ? "%s \xe2\x80\x94 built-in theme" : "%s \xe2\x80\x94 your theme",
                          name.c_str());
    return hit;
}

// ── Theme name prompt ─────────────────────────────────────────────────────────
//
// Shared by SAVE AS and RENAME. Says why a name is refused instead of just
// greying the button, and says so when a name will replace a saved theme.
// Returns true on the frame a usable name is committed, written to `out`.

static std::string trimmed(const char* s)
{
    std::string r = s;
    const size_t b = r.find_first_not_of(' ');
    if (b == std::string::npos) return {};
    return r.substr(b, r.find_last_not_of(' ') - b + 1);
}

static bool theme_name_popup(const char* id, const char* title, const char* verb,
                             const std::string& initial, const std::string& current,
                             const AppSettings& settings, std::string& out)
{
    bool committed = false;
    ui_push_dialog_style();
    if (ImGui::BeginPopup(id)) {
        constexpr float BODY_W = 280.0f;
        ui_dialog_title(title, BODY_W);

        static char buf[64] = {};
        if (ImGui::IsWindowAppearing()) {
            std::snprintf(buf, sizeof(buf), "%s", initial.c_str());
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(BODY_W);
        const bool enter = ImGui::InputText("##theme_name", buf, sizeof(buf),
                                            ImGuiInputTextFlags_EnterReturnsTrue);

        const std::string name = trimmed(buf);
        const bool builtin  = theme_is_builtin(name);
        const bool replaces = !builtin && name != current && settings.themes.count(name);
        const bool ok       = !name.empty() && !builtin && name != current;

        if (builtin)
            ImGui::TextColored(col_error(), "\"%s\" is a built-in theme.", name.c_str());
        else if (replaces)
            ImGui::TextColored(col_warning(), "Replaces your saved \"%s\".", name.c_str());
        else
            ImGui::TextDisabled(" ");
        ImGui::Spacing();

        constexpr float BW = 130.0f, BGAP = 8.0f;
        ui_dialog_row(BW * 2.0f + BGAP);

        ImGui::BeginDisabled(!ok);
        if ((ui_solid_button(replaces ? "REPLACE" : verb, { BW, UI_DIALOG_BH },
                             btn_write_base(), btn_write_hov()) || enter) && ok) {
            out = name;
            committed = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();

        ImGui::SameLine(0, BGAP);
        if (ui_grid_button("CANCEL", { BW, UI_DIALOG_BH }) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            ImGui::CloseCurrentPopup();

        ImGui::EndPopup();
    }
    ui_pop_dialog_style();
    return committed;
}

// "<name> copy", or "<name> copy 2", 3 … — the first one not already taken.
static std::string copy_name(const AppSettings& settings, const std::string& base)
{
    std::string n = base + " copy";
    for (int i = 2; settings.themes.count(n) || theme_is_builtin(n); ++i)
        n = base + " copy " + std::to_string(i);
    return n;
}

static void section(const char* title, bool first = false)
{
    if (!first) {
        themed_sep();
        ImGui::Spacing();
    }
    ImGui::TextColored(accent_col(), "%s", title);
    themed_sep();
    ImGui::Spacing();
}

static void disabled_tip(const char* text)
{
    // Wrapped: some, like the MCP action hints, run to a few sentences.
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// ── Base colors ───────────────────────────────────────────────────────────────
//
// BASIC edits a dozen colors instead of eighty. Each base color is one token of
// the theme (its anchor) plus the tokens that follow it: hover shades, darker
// plates, the instrument and map details drawn in the same color. The ratios
// are measured off Tactical, so a base edit lands where the hand-tuned palette
// would have put it.
//
// Followers are only rewritten when their base is edited. Until then every
// token keeps the value its theme gave it — opening BASIC on a built-in changes
// nothing, and an ADVANCED tweak stands until its base color is moved.

// `c` scaled by `k`, keeping `dst`'s own alpha: a follower's transparency is
// part of how it is drawn (an overlay, a wash), not part of its color.
static void follow(ImVec4& dst, const ImVec4& c, float k = 1.0f)
{
    dst = { std::min(1.0f, c.x * k), std::min(1.0f, c.y * k),
            std::min(1.0f, c.z * k), dst.w };
}

// Text on an accent plate (a lit tab, the DISARMED slab): near-background on a
// bright accent, body text on a dark one. Depends on two bases, so both call it.
static void follow_text_on_accent(ThemeVars& t)
{
    const ImVec4& a = t.accent;
    const float lum = 0.2126f * a.x + 0.7152f * a.y + 0.0722f * a.z;
    if (lum > 0.45f) follow(t.col_active_text, t.bg_panel, 0.52f);
    else             follow(t.col_active_text, t.col_text, 1.1f);
}

struct BaseColor {
    const char*         label;
    const char*         hint;
    ImVec4 ThemeVars::* anchor;
    void              (*follow)(ThemeVars&);   // null: nothing follows it
};

static const BaseColor k_base_colors[] = {
    { "Background", "Panels and bars; wells, strips and backdrops follow",
      &ThemeVars::bg_panel, [](ThemeVars& t) {
        const ImVec4 c = t.bg_panel;
        follow(t.bg_topbar, c, 0.67f);
        follow(t.bg_param_list, c, 0.67f);    follow(t.bg_sidebar_left, c, 0.81f);
        follow(t.bg_video, c, 0.44f);         follow(t.bg_map, c, 0.44f);
        follow(t.map_tile_placeholder, c, 0.44f);
        follow(t.ah_overlay_bg, c, 0.44f);    follow(t.ah_pitch_label_bg, c, 0.44f);
        follow(t.map_attr_bg, c, 0.44f);
        follow(t.bg_child_dark, c, 1.33f);    // header strips
        follow(t.bg_child_darker, c, 0.89f);  follow(t.ekf_bg, c, 0.89f);
        follow(t.btn_intlk_off_base, c, 1.04f);  // the plain button plate
        follow_text_on_accent(t);
    } },
    { "Lines", "Separators and panel seams",
      &ThemeVars::separator, [](ThemeVars& t) {
        const ImVec4 c = t.separator;
        follow(t.panel_border, c, 1.13f);     follow(t.ah_border, c, 1.13f);
        follow(t.border_tab, c);              follow(t.border_form, c);
        follow(t.ekf_outline, c);
    } },
    { "Text", "Body text, controls, horizon markings",
      &ThemeVars::col_text, [](ThemeVars& t) {
        const ImVec4 c = t.col_text;
        follow(t.col_text_on_dark, c, 1.11f); follow(t.ah_horizon_line, c, 1.11f);
        follow(t.ah_pitch_label, c, 1.02f);   follow(t.ah_pitch_ladder, c, 0.89f);
        follow_text_on_accent(t);
    } },
    { "Labels", "Field labels and log; muted text follows",
      &ThemeVars::col_log, [](ThemeVars& t) {
        const ImVec4 c = t.col_log;
        follow(t.map_attr_text, c);           follow(t.ekf_label, c);
        follow(t.ah_roll_arc, c);             follow(t.ah_roll_tick, c, 1.12f);
        follow(t.ah_roll_label, c, 1.06f);
        follow(t.col_no_link_muted, c, 0.82f); follow(t.col_no_link, c, 0.61f);
        follow(t.btn_disarm_base, c, 0.29f);
    } },
    { "Accent", "Headings, selection, DISARMED; write buttons follow",
      &ThemeVars::accent, [](ThemeVars& t) {
        const ImVec4 c = t.accent;
        follow(t.col_disarmed, c);            follow(t.map_vehicle_ring, c);
        follow(t.ah_heading_text, c);         follow(t.ah_crosshair, c, 1.05f);
        follow(t.ah_roll_pointer, c, 1.05f);
        follow(t.btn_tab_active_base, c);     follow(t.btn_tab_active_hov, c, 1.06f);
        follow(t.flash_normal_hov, c);        follow(t.flash_normal_press, c);
        follow(t.btn_write_base, c, 0.38f);   follow(t.btn_write_hov, c, 0.52f);
        follow(t.flash_pending_base, c, 0.38f); follow(t.flash_pending_hov, c, 0.52f);
        follow_text_on_accent(t);
    } },
    { "Highlight", "Selected rows, open headers, scrollbars, sliders",
      &ThemeVars::highlight, nullptr },   // apply_global_theme shades it
    { "Data", "Live telemetry values",
      &ThemeVars::col_data, [](ThemeVars& t) {
        const ImVec4 c = t.col_data;
        follow(t.ah_airspeed_text, c);        follow(t.ah_throttle_text, c);
        follow(t.map_vehicle_fill, c);
    } },
    { "OK", "Nominal state; accepted commands follow",
      &ThemeVars::col_ok, [](ThemeVars& t) {
        const ImVec4 c = t.col_ok;
        follow(t.flash_accepted_base, c, 0.40f); follow(t.flash_accepted_hov, c, 0.54f);
    } },
    { "Warning", "Cautions, low battery, reboot needed",
      &ThemeVars::col_warning, [](ThemeVars& t) {
        follow(t.col_reboot, t.col_warning);
    } },
    { "Danger", "Errors, the ARMED annunciator, flight track",
      &ThemeVars::col_error, [](ThemeVars& t) {
        const ImVec4 c = t.col_error;
        follow(t.col_error_alt, c, 1.1f);     follow(t.col_armed, c);
        follow(t.map_track, c, 1.07f);
    } },
    { "Danger buttons", "Exit, arm, stop, disconnect, delete; rejected commands",
      &ThemeVars::btn_stop_base, [](ThemeVars& t) {
        const ImVec4 c = t.btn_stop_base;
        follow(t.btn_stop_hov, c, 1.49f);
        follow(t.btn_arm_base, c, 0.90f);
        follow(t.btn_disconnect_base, c, 0.90f); follow(t.btn_disconnect_hov, c, 1.35f);
        follow(t.flash_rejected_base, c, 1.45f); follow(t.flash_rejected_hov, c, 1.94f);
    } },
    { "Sky", "Artificial horizon, above the line",
      &ThemeVars::ah_sky, nullptr },
    { "Ground", "Artificial horizon, below the line",
      &ThemeVars::ah_ground, nullptr },
    { "Plugin rail", "Plugin column seams and captions",
      &ThemeVars::plugin_accent, [](ThemeVars& t) {
        follow(t.plugin_accent_dim, t.plugin_accent, 0.81f);
    } },
};

// ── draw_themes_panel ─────────────────────────────────────────────────────────
//
// Colour edits apply to the live UI at once but are only kept on SAVE — the
// panel says which theme is edited, and asks before anything throws edits away.
// Everything outside APPEARANCE (tones, HUD, map source) saves on change.

void draw_themes_panel(AppSettings& settings, const std::vector<VehicleChip>& vehicles)
{
    static constexpr ImGuiColorEditFlags kPickFlags =
        ImGuiColorEditFlags_NoInputs        |  // compact: swatch only, popup on click
        ImGuiColorEditFlags_AlphaBar        |
        ImGuiColorEditFlags_AlphaPreviewHalf;

    const std::string active = settings.active_theme;
    const bool active_builtin = theme_is_builtin(active);
    ThemeVars saved;
    const bool known  = theme_lookup(settings, active, saved);
    const bool edited = known && !theme_equal(g_theme, saved);

    auto activate = [&](const std::string& name) {
        ThemeVars t;
        if (!theme_lookup(settings, name, t)) return;
        settings.active_theme = name;
        g_theme = t;
        apply_global_theme(ImGui::GetStyle());
        settings_save(settings);
    };

    section("MAVLINK", true);

    // ── GCS system ID ─────────────────────────────────────────────────────────
    // What this ground station sends as. Only changed on APPLY: passing through the
    // numbers on the way to the one being typed must not go out on the wire.
    {
        static int s_sysid = -1;
        if (s_sysid < 0) s_sysid = settings.gcs_sysid;

        const auto apply = [&] {
            settings.gcs_sysid = s_sysid;
            MavlinkSender::set_gcs_sysid((uint8_t)s_sysid);
            settings_save(settings);
            gcs_log("GCS system ID now %d", s_sysid);
        };

        ImGui::TextDisabled("GCS system ID (0 to 255)");
        const float apply_w = ImGui::CalcTextSize("APPLY").x + 24.0f;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - apply_w - 4.0f);
        if (ImGui::InputInt("##gcs_sysid", &s_sysid, 0, 0))
            s_sysid = std::clamp(s_sysid, 0, 255);
        ImGui::SameLine(0, 4);
        bool any_armed = false;
        for (const VehicleChip& v : vehicles) any_armed = any_armed || v.armed;
        ImGui::BeginDisabled(s_sysid == settings.gcs_sysid);
        if (ui_grid_button("APPLY##gcs_sysid", { apply_w, 0.0f })) {
            if (any_armed) ImGui::OpenPopup("##confirm_gcs_sysid");
            else           apply();
        }
        ImGui::EndDisabled();
        if (ui_confirm_popup("##confirm_gcs_sysid", "CHANGE GCS SYSTEM ID",
                             "A vehicle is armed. Sticks and GCS failsafe may stop working.",
                             "CHANGE", btn_disconnect_base()) == UiConfirm::Confirmed)
            apply();

        // What the number being shown would do, before and after it is applied.
        ImGui::PushTextWrapPos(0.0f);
        if (s_sysid == 0)
            ImGui::TextColored(col_warning(), "0 is MAVLink's broadcast address, not meant to identify a sender.");
        for (const VehicleChip& v : vehicles)
            if (v.id.sysid == s_sysid) {
                ImGui::TextColored(col_error(), "Vehicle (%u) has this ID too. Each system should have its own.",
                                   (unsigned)v.number);
                break;
            }
        if (s_sysid != MavlinkSender::GCS_SYSID_DEFAULT)
            ImGui::TextColored(col_warning(), "On ArduPilot, set MAV_GCS_SYSID (SYSID_MYGCS on older firmware) to match, or "
                               "joystick, RC override and GCS failsafe will not work.");
        else
            ImGui::TextDisabled("255 is the usual value, and what ArduPilot expects by default.");
        ImGui::PopTextWrapPos();
    }

    section("FILES");

    // ── Save folder ───────────────────────────────────────────────────────────
    // One folder for everything the app saves on the operator's behalf, chosen
    // in the file browser rather than typed.
    {
        static const FileDialogSpec DIR_DLG = { "save_dir_dlg", "SAVE FOLDER", nullptr, "",
                                                /*for_save=*/false };
        const auto apply = [&](const std::string& dir) {
            settings.save_dir = dir;
            save_dir_set(dir);
            Tlog::set_dir(save_dir("tlogs"));
            offline_maps_set_root(save_dir("offline_maps"));
            settings_save(settings);
            gcs_log("saving to %s", save_dir().c_str());
        };

        ImGui::TextDisabled("Save folder");
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(save_dir().c_str());
        ImGui::PopTextWrapPos();

        const float half = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
        if (ui_grid_button("CHANGE##save_dir", { half, 0.0f }))
            file_dialog_open(DIR_DLG, save_dir());
        ImGui::SameLine(0, 4);
        ImGui::BeginDisabled(settings.save_dir.empty());
        if (ui_grid_button("DEFAULT##save_dir", { -1.0f, 0.0f })) apply({});
        ImGui::EndDisabled();

        std::string chosen;
        if (file_dialog_poll(DIR_DLG.key, chosen)) apply(chosen);

        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Telemetry logs go in tlogs/, video snapshots in snapshots/, "
                            "areas saved for offline use in offline_maps/ and the console's "
                            "scripts in scripts/. "
                            "A log already being written stays where it is.");
        ImGui::PopTextWrapPos();
    }

    // ── Telemetry logs ────────────────────────────────────────────────────────
    // Takes effect at once, on the vehicles already connected too.
    {
        bool on = settings.tlog_enabled;
        if (ImGui::Checkbox("Telemetry logs (.tlog)", &on)) {
            settings.tlog_enabled = on;
            Tlog::set_enabled(on);
            settings_save(settings);
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("One file per vehicle, every message both ways.");
        ImGui::PopTextWrapPos();
    }

    section("GPU");

    // ── Which GPUs are in use ─────────────────────────────────────────────────
    // Rendering is the system's choice, made when the window opens, so this
    // only says which it made. Video decoding is chosen per feed, in the video
    // panel's DECODER SETTINGS; this lists what it can choose from.
    {
        const GpuInfo& g = gpu_info();
        ImGui::TextDisabled("Rendering  (map, 3D view, interface)");
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(g.renderer.empty() ? "Unknown: the driver did not say" : g.renderer.c_str());
        if (!g.vendor.empty() || !g.version.empty())
            ImGui::TextDisabled("%s  \xc2\xb7  OpenGL %s", g.vendor.c_str(), g.version.c_str());
        ImGui::TextDisabled("Chosen by the system and driver when the app starts. On a laptop with "
                            "two GPUs, set it in the system's graphics settings for this app.");
        ImGui::PopTextWrapPos();

        ImGui::Spacing();
        ImGui::TextDisabled("Video decoding");
        const std::vector<VideoDecodeDevice>& devs = video_decode_devices();
        ImGui::PushTextWrapPos(0.0f);
        if (devs.empty())
            ImGui::TextUnformatted("No GPU decoders found: video is decoded on the CPU.");
        for (const VideoDecodeDevice& d : devs)
            ImGui::TextUnformatted(d.label.c_str());
        ImGui::TextDisabled("Chosen per feed under DECODER SETTINGS on the video panel.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
    }

    section("TERRAIN");

    // ── Terrain clearance ─────────────────────────────────────────────────────
    // How near the ground a planned path may come before the mission tab, the
    // 3D map and GO HERE warn about it.
    {
        float m = settings.terrain_clearance_m;
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Warn when a mission leg or GO HERE path comes within");
        ImGui::PopTextWrapPos();
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderFloat("##terrain_clear", &m, 0.0f, 300.0f, "CLEARANCE  %.0f M")) {
            settings.terrain_clearance_m = m;
            set_terrain_clearance_m(m);
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
            settings_save(settings);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("of the terrain data (bare ground: no trees or buildings)");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
    }

    // ── Terrain source ────────────────────────────────────────────────────────
    // Laid out as MAP SOURCE below. The attribution is what the 3D map shows
    // and the mission tab quotes, so it says how far the data can be trusted.
    {
        static char s_turl[512]  = {};
        static char s_tattr[160] = {};
        static int  s_tenc       = 0;
        static bool s_tinit      = false;
        if (!s_tinit) {
            strncpy(s_turl,  settings.terrain_url.c_str(),         sizeof(s_turl)  - 1);
            strncpy(s_tattr, settings.terrain_attribution.c_str(), sizeof(s_tattr) - 1);
            s_tenc  = settings.terrain_encoding;
            s_tinit = true;
        }
        const auto apply = [&] {
            settings.terrain_url         = s_turl;
            settings.terrain_encoding    = s_tenc;
            settings.terrain_attribution = s_tattr;
            terrain_set_source(settings.terrain_url, (TerrainEncoding)settings.terrain_encoding,
                               settings.terrain_attribution);
            settings_save(settings);
        };

        ImGui::TextDisabled("Terrain URL  ({z} {x} {y} placeholders, PNG)");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputText("##terrain_url", s_turl, sizeof(s_turl));

        ImGui::Spacing();
        ImGui::TextDisabled("Encoding");
        static const char* k_encs[] = { "TERRARIUM  (AWS Terrain Tiles)",
                                        "TERRAIN-RGB  (Mapbox, MapTiler)" };
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::Combo("##terrain_enc", &s_tenc, k_encs, 2);

        ImGui::Spacing();
        ImGui::TextDisabled("Attribution  (include its accuracy)");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputText("##terrain_attr", s_tattr, sizeof(s_tattr));

        ImGui::Spacing();
        if (ui_grid_button("APPLY##terrain", { -1.0f, 0.0f })) apply();
        ImGui::Spacing();
        if (ui_grid_button("RESET TO DEFAULT##terrain", { -1.0f, 0.0f })) {
            strncpy(s_turl,  TERRAIN_DEFAULT_URL,         sizeof(s_turl)  - 1);
            strncpy(s_tattr, TERRAIN_DEFAULT_ATTRIBUTION, sizeof(s_tattr) - 1);
            s_tenc = (int)TerrainEncoding::Terrarium;
            apply();
        }
        ImGui::Spacing();
    }

    section("MAP SOURCE");

    // ── Map tile source ───────────────────────────────────────────────────────
    //
    // Edited in buffers and applied together by APPLY: a key typed a character at a
    // time must not be sent to the provider at each one.
    {
        static int  s_provider = 0;
        static int  s_kind     = 0;
        static int  s_gibs_layer = 0;
        static char s_gibs_date[16] = {};
        static char s_esri_key[256]   = {};
        static char s_google_key[256] = {};
        static char s_custom_key[256] = {};
        static char s_url_buf[512]    = {};
        static char s_attr_buf[128]   = {};
        static bool s_map_init        = false;
        if (!s_map_init) {
            s_provider = settings.tile_provider;
            s_kind     = settings.tile_kind;
            s_gibs_layer = settings.tile_gibs_layer;
            strncpy(s_gibs_date, settings.tile_source().gibs_date.c_str(), sizeof(s_gibs_date) - 1);
            strncpy(s_esri_key,   settings.tile_key_esri.c_str(),    sizeof(s_esri_key)   - 1);
            strncpy(s_google_key, settings.tile_key_google.c_str(),  sizeof(s_google_key) - 1);
            strncpy(s_custom_key, settings.tile_key_custom.c_str(),  sizeof(s_custom_key) - 1);
            strncpy(s_url_buf,    settings.tile_url.c_str(),         sizeof(s_url_buf)    - 1);
            strncpy(s_attr_buf,   settings.tile_attribution.c_str(), sizeof(s_attr_buf)   - 1);
            s_map_init = true;
        }

        const auto apply = [&] {
            settings.tile_provider    = s_provider;
            settings.tile_kind        = s_kind;
            settings.tile_gibs_layer  = s_gibs_layer;
            settings.tile_gibs_date   = s_gibs_date;
            settings.tile_key_esri    = s_esri_key;
            settings.tile_key_google  = s_google_key;
            settings.tile_key_custom  = s_custom_key;
            settings.tile_url         = s_url_buf;
            settings.tile_attribution = s_attr_buf;
            map_view_set_tile_source(settings.tile_source());
            settings_save(settings);
        };

        ImGui::TextDisabled("Provider");
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::BeginCombo("##tile_provider", tile_provider_label((TileProvider)s_provider))) {
            static constexpr TileProvider ORDER[] = {
                TileProvider::Esri, TileProvider::Google, TileProvider::Sentinel2,
                TileProvider::NasaGibs, TileProvider::OpenStreetMap, TileProvider::Custom,
            };
            for (const TileProvider p : ORDER)
                if (ImGui::Selectable(tile_provider_label(p), (int)p == s_provider))
                    s_provider = (int)p;
            ImGui::EndCombo();
        }

        ImGui::Spacing();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", tile_provider_note((TileProvider)s_provider));
        ImGui::TextDisabled("You are responsible for following the terms of the map service you use.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();

        if (tile_provider_has_kinds((TileProvider)s_provider)) {
            ImGui::TextDisabled("Data");
            const float w = (ImGui::GetContentRegionAvail().x - 8.0f) / TILE_KIND_COUNT;
            for (int k = 0; k < TILE_KIND_COUNT; ++k) {
                if (k) ImGui::SameLine(0, 4);
                ImGui::PushID(k);
                if (ui_grid_button(tile_kind_label((TileKind)k), { w, 0.0f }, s_kind == k)) s_kind = k;
                ImGui::PopID();
            }
            ImGui::Spacing();
        }

        if ((TileProvider)s_provider == TileProvider::NasaGibs) {
            ImGui::TextDisabled("Layer");
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo("##gibs_layer", tile_gibs_layer(s_gibs_layer).label)) {
                for (int i = 0; i < tile_gibs_layer_count(); ++i)
                    if (ImGui::Selectable(tile_gibs_layer(i).label, i == s_gibs_layer)) {
                        s_gibs_layer = i;
                        // Already on GIBS: show it. Coming from another provider
                        // waits for APPLY, like everything else.
                        if ((TileProvider)settings.tile_provider == TileProvider::NasaGibs) apply();
                    }
                ImGui::EndCombo();
            }
            ImGui::Spacing();

            if (tile_gibs_layer(s_gibs_layer).dated) {
                // Applied at once, not on APPLY: stepping through days looking for a
                // clear one is the whole use of this.
                const auto set_date = [&](const std::string& d) {
                    strncpy(s_gibs_date, d.c_str(), sizeof(s_gibs_date) - 1);
                    s_gibs_date[sizeof(s_gibs_date) - 1] = 0;
                    if ((TileProvider)settings.tile_provider == TileProvider::NasaGibs ||
                        (TileProvider)s_provider == TileProvider::NasaGibs) apply();
                };
                constexpr float STEP_W = 34.0f, TODAY_W = 58.0f;
                const std::string today = tile_date_today();

                ImGui::TextDisabled("Date (UTC)");
                if (ui_grid_button("\xe2\x86\x90##gibs_prev", { STEP_W, 0.0f }))
                    set_date(tile_date_add(s_gibs_date, -1));
                ImGui::SameLine(0, 4);
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - STEP_W - TODAY_W - 8.0f);
                ImGui::InputText("##gibs_date", s_gibs_date, sizeof(s_gibs_date));
                if (ImGui::IsItemDeactivatedAfterEdit()) set_date(s_gibs_date);
                ImGui::SameLine(0, 4);
                const bool at_today = std::string(s_gibs_date) >= today;
                ImGui::BeginDisabled(at_today);
                if (ui_grid_button("\xe2\x86\x92##gibs_next", { STEP_W, 0.0f }))
                    set_date(tile_date_add(s_gibs_date, 1));
                ImGui::EndDisabled();
                ImGui::SameLine(0, 4);
                if (ui_grid_button("TODAY##gibs", { TODAY_W, 0.0f })) set_date(today);
                ImGui::Spacing();
            }
        }

        const auto key_field = [](const char* label, const char* id, char* buf, size_t len) {
            ImGui::TextDisabled("%s", label);
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputText(id, buf, len, ImGuiInputTextFlags_Password);
            ImGui::Spacing();
        };
        switch ((TileProvider)s_provider) {
        case TileProvider::Esri:
            key_field("ArcGIS API key", "##tile_key_esri", s_esri_key, sizeof(s_esri_key));
            break;
        case TileProvider::OpenStreetMap:
        case TileProvider::Sentinel2:
        case TileProvider::NasaGibs:
            break;
        case TileProvider::Google:
            key_field("Google API key", "##tile_key_google", s_google_key, sizeof(s_google_key));
            break;
        case TileProvider::Custom:
            ImGui::TextDisabled("Tile URL  ({z} {x} {y} placeholders)");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputText("##tile_url", s_url_buf, sizeof(s_url_buf));
            ImGui::Spacing();
            key_field("API key  (fills {key})", "##tile_key_custom", s_custom_key, sizeof(s_custom_key));
            ImGui::TextDisabled("Attribution");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputText("##tile_attr", s_attr_buf, sizeof(s_attr_buf));
            ImGui::Spacing();
            break;
        }

        const std::string status = map_view_tile_status();
        if (!status.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(g_theme.col_error, "%s", status.c_str());
            ImGui::PopTextWrapPos();
            ImGui::Spacing();
        }

        if (ui_grid_button("APPLY##map", { -1.0f, 0.0f })) apply();

        ImGui::Spacing();
        if (ui_grid_button("RESET TO DEFAULT##map", { -1.0f, 0.0f })) {
            // Back to Esri, and the custom URL with it. Keys are kept: retyping one
            // is more trouble than leaving it unused.
            s_provider = (int)TileProvider::Esri;
            s_kind     = (int)TileKind::Satellite;
            strncpy(s_url_buf,  TILE_ESRI_URL,         sizeof(s_url_buf)  - 1);
            strncpy(s_attr_buf, TILE_ESRI_ATTRIBUTION, sizeof(s_attr_buf) - 1);
            apply();
        }
        ImGui::Spacing();
    }

    section("OFFLINE MAPS");

    // ── Areas saved for offline use ───────────────────────────────────────────
    // The imagery of the source applied above and the terrain heights, within a
    // circle, downloaded now to be flown later without a link. See offline_maps.hpp.
    {
        static char   s_name[64]   = {};
        static double s_lat = 0.0, s_lon = 0.0;
        static bool   s_seeded     = false;
        static float  s_radius_km  = 5.0f;
        static int    s_max_zoom   = 17;
        static std::string s_delete_id, s_delete_name;

        // The estimate is counted tile by tile, so only when what it counts changes.
        static OfflineRequest  s_est_for;
        static OfflineEstimate s_est;
        static bool            s_est_valid = false;

        const TileSourceConfig source = settings.tile_source();
        const int zmax = offline_source_max_zoom(source);
        const int zmin = std::min(10, zmax);
        s_max_zoom = std::clamp(s_max_zoom, zmin, zmax);

        if (!s_seeded) s_seeded = map_view_center(s_lat, s_lon);
        if (!s_name[0]) snprintf(s_name, sizeof(s_name), "Area %zu", offline_regions().size() + 1);

        OfflineRequest req;
        req.name        = s_name;
        req.lat         = s_lat;
        req.lon         = s_lon;
        req.radius_km   = s_radius_km;
        req.imagery     = source;
        req.max_zoom    = s_max_zoom;
        req.terrain_url = settings.terrain_url;
        req.terrain_enc = (TerrainEncoding)settings.terrain_encoding;

        const char* problem = offline_source_problem(source);
        const OfflineProgress prog = offline_download_progress();

        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Save the map and terrain around a point to fly there without a link. "
                            "Kept in the save folder until deleted, not in the cache.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();

        ImGui::BeginDisabled(prog.running);

        ImGui::TextDisabled("Name");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputText("##offline_name", s_name, sizeof(s_name));

        ImGui::Spacing();
        ImGui::TextDisabled("Centre  (latitude, longitude)");
        const float half = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
        ImGui::SetNextItemWidth(half);
        if (ImGui::InputDouble("##offline_lat", &s_lat, 0.0, 0.0, "%.6f")) {
            s_lat    = std::clamp(s_lat, -85.0, 85.0);
            s_seeded = true;
        }
        ImGui::SameLine(0, 4);
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::InputDouble("##offline_lon", &s_lon, 0.0, 0.0, "%.6f")) {
            s_lon    = std::clamp(s_lon, -180.0, 180.0);
            s_seeded = true;
        }
        // The flat map has no centre until it has been shown somewhere.
        double map_lat, map_lon;
        const bool map_has_centre = map_view_center(map_lat, map_lon);
        ImGui::BeginDisabled(!map_has_centre);
        if (ui_grid_button("USE MAP CENTRE##offline", { -1.0f, 0.0f })) {
            s_lat    = map_lat;
            s_lon    = map_lon;
            s_seeded = true;
        }
        ImGui::EndDisabled();

        ImGui::Spacing();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##offline_radius", &s_radius_km, 1.0f, (float)OFFLINE_MAX_RADIUS_KM,
                           "RADIUS  %.0f KM");
        s_radius_km = std::clamp(s_radius_km, 0.1f, (float)OFFLINE_MAX_RADIUS_KM);

        // The zoom, and what it means on the ground at the centre.
        const double m_per_px = 156543.03392 * std::cos(s_lat * 3.14159265358979 / 180.0) /
                                (double)(1 << s_max_zoom);
        char zfmt[48];
        snprintf(zfmt, sizeof(zfmt), "MAX ZOOM  %%d  (~%.1f M/PX)", m_per_px);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderInt("##offline_zoom", &s_max_zoom, zmin, zmax, zfmt);
        s_max_zoom = std::clamp(s_max_zoom, zmin, zmax);

        ImGui::EndDisabled();

        const auto same = [](const OfflineRequest& a, const OfflineRequest& b) {
            return a.lat == b.lat && a.lon == b.lon && a.radius_km == b.radius_km &&
                   a.max_zoom == b.max_zoom && a.imagery == b.imagery;
        };
        // Not while a slider is held: a big area takes tens of ms to count, every frame.
        if (!s_est_valid || (!same(req, s_est_for) && !ImGui::IsAnyItemActive())) {
            s_est       = offline_estimate(req);
            s_est_for   = req;
            s_est_valid = true;
        }
        const int  est_total = s_est.imagery_tiles + s_est.terrain_tiles;
        const bool too_big   = s_est.imagery_tiles + s_est.terrain_tiles > OFFLINE_MAX_TILES;

        ImGui::Spacing();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Map: %s", tile_provider_label(source.provider));
        if (problem) {
            ImGui::TextColored(g_theme.col_error, "%s", problem);
        } else {
            ImGui::Text("%d map tiles + %d terrain tiles, about %.0f MB", s_est.imagery_tiles,
                        s_est.terrain_tiles, (double)s_est.bytes / (1024.0 * 1024.0));
            if (too_big)
                ImGui::TextColored(g_theme.col_error, "More than %d tiles. Make the radius smaller "
                                   "or the zoom shallower.", OFFLINE_MAX_TILES);
            else if (est_total > 30000)
                ImGui::TextColored(g_theme.col_warning, "A large download: it will take a while, "
                                   "and heavy use may get the app blocked by the map source.");
        }
        ImGui::PopTextWrapPos();
        ImGui::Spacing();

        if (prog.running) {
            char t[96];
            snprintf(t, sizeof(t), "%d / %d  \xc2\xb7  %.0f MB%s", prog.done + prog.failed, prog.total,
                     (double)prog.bytes / (1024.0 * 1024.0), prog.failed ? "  \xc2\xb7  some failed" : "");
            ui_progress_bar(t, prog.total ? (float)(prog.done + prog.failed) / (float)prog.total : 0.0f, 8.0f);
            ImGui::Spacing();
            if (ui_grid_button("CANCEL##offline", { -1.0f, 0.0f })) offline_download_cancel();
        } else {
            // Not until a centre is chosen: 0, 0 is open sea, not a default anyone means.
            if (!s_seeded) {
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(g_theme.col_warning, "Type a centre, or use the map's once it shows a place.");
                ImGui::PopTextWrapPos();
            }
            ImGui::BeginDisabled(problem != nullptr || too_big || !s_name[0] || !s_seeded);
            if (ui_grid_button("DOWNLOAD##offline", { -1.0f, 0.0f }) && offline_download_start(req))
                s_name[0] = 0;   // a fresh name for the next one
            ImGui::EndDisabled();
        }
        if (!prog.running && !prog.result.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(prog.result_ok ? g_theme.col_ok : g_theme.col_warning, "%s", prog.result.c_str());
            ImGui::PopTextWrapPos();
        }

        // ── Saved areas ───────────────────────────────────────────────────────
        const std::vector<OfflineRegion> regions = offline_regions();
        ImGui::Spacing();
        ImGui::TextDisabled(regions.empty() ? "No areas saved" : "Saved areas");
        for (const OfflineRegion& r : regions) {
            ImGui::PushID(r.id.c_str());
            const float del_w = ImGui::CalcTextSize("DELETE").x + 16.0f;
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(r.name.c_str());
            if (!r.complete) {
                ImGui::SameLine();
                ImGui::TextColored(g_theme.col_warning, "INCOMPLETE");
            }
            ImGui::SameLine(ImGui::GetContentRegionMax().x - del_w);
            if (ui_grid_button("DELETE", { del_w, 0.0f })) {
                s_delete_id   = r.id;
                s_delete_name = r.name;
                ImGui::OpenPopup("##confirm_offline_delete");
            }
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("%.5f, %.5f  \xc2\xb7  %.0f km  \xc2\xb7  zoom %d  \xc2\xb7  %.0f MB",
                                r.lat, r.lon, r.radius_km, r.max_zoom, (double)r.bytes / (1024.0 * 1024.0));
            ImGui::TextDisabled("%s%s", r.source.c_str(),
                                r.failed ? ("  \xc2\xb7  " + std::to_string(r.failed) + " tiles missing").c_str() : "");
            ImGui::PopTextWrapPos();

            const std::string q = "Delete \"" + s_delete_name + "\" and its tiles?";
            if (ui_confirm_popup("##confirm_offline_delete", "DELETE OFFLINE AREA", q.c_str(),
                                 "DELETE", btn_disconnect_base()) == UiConfirm::Confirmed)
                offline_region_delete(s_delete_id);
            ImGui::PopID();
            ImGui::Spacing();
        }
    }

    section("MAP ICONS");

    // ── Vehicle symbols ───────────────────────────────────────────────────────
    //
    // Saved on change. The strip below draws what each kind of vehicle gets
    // under the chosen style, so BY VEHICLE TYPE shows its own mapping rather
    // than leaving it to be guessed.
    {
        static const char* k_styles[] = {
            "Legacy arrow", "By vehicle type", "Plane", "Multicopter", "Helicopter",
        };
        int style = std::clamp(settings.map_icon_style, 0, 4);
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::Combo("##map_icon_style", &style, k_styles, IM_ARRAYSIZE(k_styles))) {
            settings.map_icon_style = style;
            map_view_set_icon_style((MapIconStyle)style);
            settings_save(settings);
        }

        struct Sample { const char* label; uint8_t type; };
        static const Sample k_samples[] = {
            { "PLANE",  MAV_TYPE_FIXED_WING   },
            { "MULTI",  MAV_TYPE_QUADROTOR    },
            { "HELI",   MAV_TYPE_HELICOPTER   },
            { "OTHER",  MAV_TYPE_GROUND_ROVER },
        };
        constexpr float CELL_H = 76.0f;
        const float  cell_w = (ImGui::GetContentRegionAvail().x - 3.0f * CARD_GAP) / 4.0f;
        ImDrawList*  dl     = ImGui::GetWindowDrawList();
        for (int i = 0; i < 4; ++i) {
            if (i) ImGui::SameLine(0, CARD_GAP);
            ImGui::Dummy({ cell_w, CELL_H });
            const ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
            dl->AddRectFilled(p0, p1, ui_col_well());
            dl->AddRect(p0, p1, ui_col_seam());
            dl->PushClipRect(p0, p1, true);
            map_draw_vehicle_symbol(dl, { (p0.x + p1.x) * 0.5f, p0.y + 31.0f }, k_samples[i].type,
                                    (MapIconStyle)style, 0.0f, 1.0f, 0.85f);
            dl->PopClipRect();
            const float tw = ui_tracked_width(g_font_micro, UI_SZ_MICRO, k_samples[i].label);
            ui_tracked_text(dl, g_font_micro, UI_SZ_MICRO, { (p0.x + p1.x - tw) * 0.5f, p1.y - 16.0f },
                            ui_col_label(), k_samples[i].label);
        }
        ImGui::Spacing();
    }

    section("ASSISTANT (MCP)");

    // ── MCP server ────────────────────────────────────────────────────────────
    //
    // Saved on change, like everything above, and applied on the next frame by
    // main.cpp's mcp_sync() — so switching actions off takes them away from a
    // client that is already connected, not just from the next one.
    {
        bool on = settings.mcp_enabled;
        if (ImGui::Checkbox("MCP server", &on)) {
            settings.mcp_enabled = on;
            settings_save(settings);
        }
        ImGui::SameLine(0, 8);
        if (!settings.mcp_enabled)
            ImGui::TextDisabled("off");
        else if (gcs_mcp_listening())
            ImGui::TextDisabled("listening on 127.0.0.1:%d", settings.mcp_port);
        else
            ImGui::TextColored(g_theme.col_error, "not running \xe2\x80\x94 port in use?");

        // Edited in a buffer and applied on release, so typing "8737" does not
        // restart the server on 8, 87 and 873 along the way.
        static int s_port = -1;
        if (s_port < 0) s_port = settings.mcp_port;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Port");
        ImGui::SameLine(110.0f);
        ImGui::SetNextItemWidth(100.0f);
        ImGui::InputInt("##mcp_port", &s_port, 0, 0);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            s_port = std::clamp(s_port, 1024, 65535);
            settings.mcp_port = s_port;
            settings_save(settings);
        }

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Token");
        ImGui::SameLine(110.0f);
        ImGui::TextDisabled("%s", settings.mcp_token.empty() ? "made on first start"
                                                             : "\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2");

        const float half = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
        ImGui::BeginDisabled(settings.mcp_token.empty());
        if (ui_grid_button("COPY TOKEN##mcp", { half, 0.0f }))
            ImGui::SetClipboardText(settings.mcp_token.c_str());
        ImGui::EndDisabled();
        ImGui::SameLine(0, 4.0f);
        // A new token cuts off every client configured with the old one.
        if (ui_grid_button("NEW TOKEN##mcp", { half, 0.0f })) {
            settings.mcp_token = mcp_generate_token();
            settings_save(settings);
        }
        disabled_tip("Clients set up with the old token stop working.");

        // Where the adapter is, for the host's config. Most hosts launch an
        // MCP server as a program over stdio; this is the program. The
        // Windows installer does not put it on PATH, so the full path is the
        // one thing a user cannot guess.
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Adapter");
        ImGui::SameLine(110.0f);
        const std::string& adapter = gcs_mcp_adapter_path();
        if (adapter.empty()) {
            ImGui::TextColored(g_theme.col_error, "not found beside the GCS");
        } else {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("%s", adapter.c_str());
            ImGui::PopTextWrapPos();
            if (ui_grid_button("COPY ADAPTER PATH##mcp", { ImGui::GetContentRegionAvail().x, 0.0f }))
                ImGui::SetClipboardText(adapter.c_str());
            disabled_tip("The program an agent host launches to reach this GCS. "
                         "Give this path as the command in the host's MCP settings; "
                         "it finds the port and token on its own.");
        }


        // Edited in a buffer and saved when the box loses focus, as the port
        // is. Agents already connected get it from get_guidelines; the copy
        // sent at connect time only reaches the next ones.
        ImGui::Spacing();
        ImGui::TextUnformatted("Instructions for agents");
        static char s_rules[4096] = {};
        static bool s_rules_init  = false;
        if (!s_rules_init) {
            std::strncpy(s_rules, settings.mcp_instructions.c_str(), sizeof(s_rules) - 1);
            s_rules_init = true;
        }
        ImGui::InputTextMultiline("##mcp_rules", s_rules, sizeof(s_rules), { -1.0f, 110.0f });
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            settings.mcp_instructions = s_rules;
            settings_save(settings);
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Sent when an agent connects, and by get_guidelines.");
        ImGui::PopTextWrapPos();

        ImGui::Spacing();
        bool act = settings.mcp_actions_enabled;
        if (ImGui::Checkbox("Allow actions", &act)) {
            settings.mcp_actions_enabled = act;
            settings_save(settings);
        }
        ImGui::SameLine(0, 8);
        ImGui::TextDisabled(act ? "the assistant can command vehicles" : "read-only");

        // One row per action. Ticked runs the moment the assistant asks;
        // unticked puts the ALLOW / REFUSE dialog in front of the operator.
        ImGui::BeginDisabled(!act);
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Run without asking \xe2\x80\x94 the rest ask on screen first:");
        ImGui::PopTextWrapPos();
        for (const McpActionInfo& a : mcp_actions()) {
            bool unasked = false;
            auto it = settings.mcp_auto_allow.find(a.tool);
            if (it != settings.mcp_auto_allow.end()) unasked = it->second;
            ImGui::PushID(a.tool);
            if (ImGui::Checkbox(a.label, &unasked)) {
                settings.mcp_auto_allow[a.tool] = unasked;
                settings_save(settings);
            }
            ImGui::PopID();
            disabled_tip(a.hint);
        }
        ImGui::Spacing();
        const float half2 = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
        if (ui_grid_button("ASK FOR ALL##mcp", { half2, 0.0f })) {
            for (const McpActionInfo& a : mcp_actions()) settings.mcp_auto_allow[a.tool] = false;
            settings_save(settings);
        }
        ImGui::SameLine(0, 4.0f);
        if (ui_grid_button("ALLOW ALL##mcp", { half2, 0.0f })) {
            for (const McpActionInfo& a : mcp_actions()) settings.mcp_auto_allow[a.tool] = true;
            settings_save(settings);
        }
        ImGui::EndDisabled();

        // Vehicles agents have reserved for themselves. A claim keeps other
        // agents off a vehicle; it never limits the operator, who can also
        // clear them all here — for an agent that died holding one, say.
        ImGui::Spacing();
        const std::vector<McpClaim> claims = gcs_mcp_claims();
        if (claims.empty()) {
            ImGui::TextDisabled("Vehicle claims: none");
        } else {
            ImGui::TextDisabled("Vehicle claims:");
            for (const McpClaim& c : claims)
                ImGui::Text("  (%u)  %s   idle %.0f s", (unsigned)c.vehicle, c.label.c_str(), c.idle_s);
            if (ui_grid_button("RELEASE ALL CLAIMS##mcp", { -1.0f, 0.0f }))
                gcs_mcp_release_claims();
        }
        ImGui::Spacing();
    }

    section("APPEARANCE");

    // ── Look ──────────────────────────────────────────────────────────────────
    // Shape and surface, whatever the app is coloured: in force at once, and kept.
    {
        const float w = (ImGui::GetContentRegionAvail().x - CARD_GAP) * 0.5f;
        const auto pick = [&](const char* label, bool& live, bool& saved, bool value) {
            if (!ui_tab_button(label, { w, 28.0f }, live == value) || live == value) return;
            live = saved = value;
            apply_global_theme(ImGui::GetStyle());
            settings_save(settings);
        };
        pick("SIMPLE##look", g_ui_rounded, settings.rounded, false);
        ImGui::SameLine(0, CARD_GAP);
        pick("ROUNDED##look", g_ui_rounded, settings.rounded, true);

        // In force as they are dragged, saved on release. Ctrl-click to type.
        const auto slider = [&](const char* id, float& live, float& saved, float scale,
                                float lo, float hi, float def, const char* fmt, const char* unit) {
            float v = live * scale;
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::SliderFloat(id, &v, lo * scale, hi * scale, fmt, ImGuiSliderFlags_AlwaysClamp)) {
                live = saved = std::round(v) / scale;
                apply_global_theme(ImGui::GetStyle());
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) settings_save(settings);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                ImGui::SetTooltip("Default %.0f%s", (double)(def * scale), unit);
            return ImGui::IsItemActive();
        };
        ImGui::BeginDisabled(!ui_rounded());
        slider("##radius", g_ui_radius, settings.corner_radius, 1.0f, UI_RADIUS_MIN, UI_RADIUS_MAX,
               UI_RADIUS_DEFAULT, "CORNER RADIUS  %.0f PX", " px");
        ImGui::EndDisabled();

        ImGui::BeginDisabled(!g_ui_glass_ok);
        pick("SOLID##look", g_ui_glass, settings.glass, false);
        ImGui::SameLine(0, CARD_GAP);
        pick("GLASS##look", g_ui_glass, settings.glass, true);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!ui_glass());
        bool dragging = slider("##blur", g_ui_blur, settings.glass_blur, 100.0f, 0.0f, 1.0f,
                               UI_BLUR_DEFAULT, "BLUR STRENGTH  %.0f%%", "%");
        dragging |= slider("##clear", g_ui_clear, settings.glass_transparency, 100.0f, 0.0f,
                           UI_CLEAR_MAX, UI_CLEAR_DEFAULT, "TRANSPARENCY  %.0f%%", "%");
        dragging |= slider("##edge", g_ui_edge, settings.glass_refraction, 100.0f, 0.0f, 1.0f,
                           UI_EDGE_DEFAULT, "EDGE REFRACTION  %.0f%%", "%");
        ImGui::EndDisabled();
        // Nothing else on screen need be glass, so there is a piece to judge by.
        if (dragging && ImGui::BeginTooltip()) {
            ImGui::Dummy({ 260.0f, 40.0f });
            ImGui::TextUnformatted("  Dialogs will look like this.");
            ImGui::Dummy({ 260.0f, 40.0f });
            ImGui::EndTooltip();
        }

        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", g_ui_glass_ok
            ? "Glass: dialogs, menus and tooltips are see-through. Both work with any theme."
            : "Glass is not available on this graphics driver.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
    }

    // ── Theme cards ───────────────────────────────────────────────────────────
    static std::string s_pending;   // theme asked for while the active one is edited
    {
        const float card_w = (ImGui::GetContentRegionAvail().x - CARD_GAP) * 0.5f;
        int col = 0;
        auto card = [&](const std::string& name, bool builtin) {
            ThemeVars t;
            if (!theme_lookup(settings, name, t)) return;
            const bool is_active = (name == active);
            if (col++ % 2) ImGui::SameLine(0, CARD_GAP);
            // The active card previews the live colours, edits and all.
            if (theme_card(name, is_active ? g_theme : t, is_active, is_active && edited,
                           builtin, { card_w, CARD_H }) && !is_active) {
                if (edited) {
                    s_pending = name;
                    ImGui::OpenPopup("##theme_switch");
                } else {
                    activate(name);
                }
            }
        };
        for (size_t i = 0; i < k_builtin_theme_count; ++i)
            card(k_builtin_themes[i].name, true);
        for (const auto& kv : settings.themes)
            if (!theme_is_builtin(kv.first)) card(kv.first, false);
    }
    ImGui::Spacing();

    // ── What the active theme is, and what can be done with it ────────────────
    if (edited)
        ImGui::TextColored(col_warning(), "Unsaved color changes.");
    else if (active_builtin)
        ImGui::TextDisabled("Built-in themes are read-only.");
    else
        ImGui::TextDisabled("Saved.");
    ImGui::Spacing();

    const float avail_w = ImGui::GetContentRegionAvail().x;
    static std::string s_saveas_initial;

    if (active_builtin) {
        const float w = (avail_w - 4.0f) * 0.5f;
        if (ui_grid_button("SAVE AS COPY\xe2\x80\xa6##theme", { w, 0.0f })) {
            s_saveas_initial = copy_name(settings, active);
            ImGui::OpenPopup("##theme_saveas");
        }
        disabled_tip("Keep these colors as a theme of your own.");
        ImGui::SameLine(0, 4);
        ImGui::BeginDisabled(!edited);
        if (ui_grid_button("REVERT##theme", { -1.0f, 0.0f }))
            ImGui::OpenPopup("##theme_revert");
        ImGui::EndDisabled();
        disabled_tip(edited ? "Go back to the built-in colors." : "Nothing to revert.");
    } else {
        const float w = (avail_w - 8.0f) / 3.0f;
        ImGui::BeginDisabled(!edited);
        // SAVE lights up only when there is something to save.
        const bool save = edited
            ? ui_solid_button("SAVE##theme", { w, 0.0f }, btn_write_base(), btn_write_hov())
            : ui_grid_button("SAVE##theme", { w, 0.0f });
        if (save) {
            settings.themes[active] = g_theme;
            settings_save(settings);
        }
        ImGui::EndDisabled();
        disabled_tip(edited ? "Keep these colors in this theme." : "No unsaved changes.");

        ImGui::SameLine(0, 4);
        if (ui_grid_button("SAVE AS\xe2\x80\xa6##theme", { w, 0.0f })) {
            s_saveas_initial = copy_name(settings, active);
            ImGui::OpenPopup("##theme_saveas");
        }
        disabled_tip("Keep these colors as a new theme.");

        ImGui::SameLine(0, 4);
        ImGui::BeginDisabled(!edited);
        if (ui_grid_button("REVERT##theme", { -1.0f, 0.0f }))
            ImGui::OpenPopup("##theme_revert");
        ImGui::EndDisabled();
        disabled_tip(edited ? "Go back to the last saved colors." : "Nothing to revert.");

        const float hw = (avail_w - 4.0f) * 0.5f;
        if (ui_grid_button("RENAME\xe2\x80\xa6##theme", { hw, 0.0f }))
            ImGui::OpenPopup("##theme_rename");
        ImGui::SameLine(0, 4);
        if (ui_grid_button("DELETE##theme", { -1.0f, 0.0f }))
            ImGui::OpenPopup("##theme_delete");
    }

    // ── Dialogs ───────────────────────────────────────────────────────────────
    std::string name;
    if (theme_name_popup("##theme_saveas", "SAVE THEME AS", "SAVE",
                         s_saveas_initial, std::string{}, settings, name)) {
        settings.themes[name]  = g_theme;
        settings.active_theme  = name;
        settings_save(settings);
    }

    if (theme_name_popup("##theme_rename", "RENAME THEME", "RENAME",
                         active, active, settings, name)) {
        // The saved copy moves; any unsaved edits stay on screen, still unsaved.
        settings.themes[name] = settings.themes[active];
        settings.themes.erase(active);
        settings.active_theme = name;
        settings_save(settings);
    }

    char question[160];
    std::snprintf(question, sizeof(question), "Delete \"%s\"? This can't be undone.", active.c_str());
    if (ui_confirm_popup("##theme_delete", "DELETE THEME", question, "DELETE",
                         btn_stop_base()) == UiConfirm::Confirmed) {
        settings.themes.erase(active);
        activate(THEME_BUILTIN_NAME);
    }

    if (ui_confirm_popup("##theme_revert", "REVERT THEME", "Discard unsaved color changes?",
                         "REVERT", btn_stop_base()) == UiConfirm::Confirmed) {
        g_theme = saved;
        apply_global_theme(ImGui::GetStyle());
    }

    // Switching away from an edited theme. A custom theme can be saved on the
    // way out; a built-in can't, so its dialog points at SAVE AS COPY instead.
    ui_push_dialog_style();
    if (ImGui::BeginPopup("##theme_switch")) {
        constexpr float BW = 110.0f, BGAP = 8.0f;
        const int n = active_builtin ? 2 : 3;
        ui_dialog_title("UNSAVED CHANGES", BW * n + BGAP * (n - 1));
        char line[160];
        std::snprintf(line, sizeof(line), "\"%s\" has unsaved color changes.", active.c_str());
        ui_dialog_text(line, ui_col_accent());
        if (active_builtin)
            ui_dialog_text("To keep them, cancel and SAVE AS COPY.", ui_col_label());
        ImGui::Spacing();

        ui_dialog_row(BW * n + BGAP * (n - 1));
        if (!active_builtin) {
            if (ui_solid_button("SAVE", { BW, UI_DIALOG_BH }, btn_write_base(), btn_write_hov())) {
                settings.themes[active] = g_theme;
                activate(s_pending);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0, BGAP);
        }
        if (ui_solid_button("DISCARD", { BW, UI_DIALOG_BH }, btn_stop_base(), btn_stop_hov())) {
            activate(s_pending);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(0, BGAP);
        if (ui_grid_button("CANCEL##switch", { BW, UI_DIALOG_BH }) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ui_pop_dialog_style();

    // ── Color editor ──────────────────────────────────────────────────────────
    ImGui::Spacing();
    if (ImGui::CollapsingHeader("CUSTOMIZE COLORS")) {
        static int s_mode = 0;   // 0 basic, 1 advanced
        ImGui::RadioButton("Basic", &s_mode, 0);
        ImGui::SameLine(0, 12);
        ImGui::RadioButton("Advanced", &s_mode, 1);
        ImGui::TextDisabled(s_mode == 0 ? "A few colors; the rest follow them."
                                        : "Every color on its own.");
        ImGui::TextDisabled("Changes show at once; SAVE keeps them.");
        ImGui::Spacing();

        bool changed = false;

        if (s_mode == 0) {
            for (const BaseColor& b : k_base_colors) {
                ImGui::PushID(b.label);
                ImVec4& col = g_theme.*b.anchor;
                if (ImGui::ColorEdit4("##base", &col.x, kPickFlags | ImGuiColorEditFlags_NoLabel)) {
                    if (b.follow) b.follow(g_theme);
                    changed = true;
                }
                ImGui::PopID();
                ImGui::SameLine(0, 8);
                ImGui::BeginGroup();
                ImGui::TextUnformatted(b.label);
                ImGui::PushFont(g_font_micro);
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextDisabled("%s", b.hint);
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
                ImGui::EndGroup();
                ImGui::Spacing();
            }
        } else {
            // Each ColorEdit4 with kPickFlags shows a compact swatch; clicking
            // opens a full picker popup.
            auto c4 = [&](const char* label, ImVec4& col) {
                changed |= ImGui::ColorEdit4(label, &col.x, kPickFlags);
            };
            ImGui::Indent(8.0f);

            if (ImGui::CollapsingHeader("TEXT & STATUS", ImGuiTreeNodeFlags_DefaultOpen)) {
                c4("Body Text",        g_theme.col_text);
                c4("Labels / Log",     g_theme.col_log);
                c4("Muted Text",       g_theme.col_no_link_muted);
                c4("Text on Accent",   g_theme.col_active_text);
                c4("Text on Plates",   g_theme.col_text_on_dark);
                c4("Accent",           g_theme.accent);
                c4("Highlight",        g_theme.highlight);
                c4("Data",             g_theme.col_data);
                c4("OK",               g_theme.col_ok);
                c4("Warning",          g_theme.col_warning);
                c4("Reboot Needed",    g_theme.col_reboot);
                c4("Error",            g_theme.col_error);
                c4("Error (alt)",      g_theme.col_error_alt);
                c4("Armed",            g_theme.col_armed);
                c4("Disarmed",         g_theme.col_disarmed);
                c4("No Link Plate",    g_theme.col_no_link);
            }

            if (ImGui::CollapsingHeader("BACKGROUNDS")) {
                c4("Panel",            g_theme.bg_panel);
                c4("Backdrop",         g_theme.bg_topbar);
                c4("Left Sidebar",     g_theme.bg_sidebar_left);
                c4("Video",            g_theme.bg_video);
                c4("Map Backdrop",     g_theme.bg_map);
                c4("Header Strips",    g_theme.bg_child_dark);
                c4("Tiles / Wells",    g_theme.bg_child_darker);
                c4("Lists",            g_theme.bg_param_list);
            }

            if (ImGui::CollapsingHeader("LINES")) {
                c4("Separator",        g_theme.separator);
                c4("Panel Seam",       g_theme.panel_border);
                c4("Tab Border",       g_theme.border_tab);
                c4("Form Border",      g_theme.border_form);
            }

            if (ImGui::CollapsingHeader("BUTTONS")) {
                c4("Button Plate",     g_theme.btn_intlk_off_base);
                c4("Button Hover",     g_theme.flash_normal_hov);
                c4("Button Press",     g_theme.flash_normal_press);
                c4("Arm",              g_theme.btn_arm_base);
                c4("Disarm",           g_theme.btn_disarm_base);
                c4("Disconnect",       g_theme.btn_disconnect_base);
                c4("Disconnect Hover", g_theme.btn_disconnect_hov);
                c4("Exit / Stop / Delete", g_theme.btn_stop_base);
                c4("Exit / Stop Hover",    g_theme.btn_stop_hov);
                c4("Write / Confirm",  g_theme.btn_write_base);
                c4("Write Hover",      g_theme.btn_write_hov);
                c4("Active Tab",       g_theme.btn_tab_active_base);
                c4("Active Tab Hover", g_theme.btn_tab_active_hov);
            }

            if (ImGui::CollapsingHeader("PLUGIN RAIL")) {
                c4("Plugin Accent",     g_theme.plugin_accent);
                c4("Plugin Accent Dim", g_theme.plugin_accent_dim);
                // Engaged has no row of its own: it follows Armed, above.
            }

            if (ImGui::CollapsingHeader("COMMAND FEEDBACK")) {
                c4("Accepted",         g_theme.flash_accepted_base);
                c4("Accepted Hover",   g_theme.flash_accepted_hov);
                c4("Rejected",         g_theme.flash_rejected_base);
                c4("Rejected Hover",   g_theme.flash_rejected_hov);
                c4("Pending",          g_theme.flash_pending_base);
                c4("Pending Hover",    g_theme.flash_pending_hov);
            }

            if (ImGui::CollapsingHeader("ARTIFICIAL HORIZON")) {
                c4("Sky",              g_theme.ah_sky);
                c4("Ground",           g_theme.ah_ground);
                c4("Horizon Line",     g_theme.ah_horizon_line);
                c4("Pitch Ladder",     g_theme.ah_pitch_ladder);
                c4("Pitch Label BG",   g_theme.ah_pitch_label_bg);
                c4("Pitch Label",      g_theme.ah_pitch_label);
                c4("Crosshair",        g_theme.ah_crosshair);
                c4("Overlay BG",       g_theme.ah_overlay_bg);
                c4("Airspeed Text",    g_theme.ah_airspeed_text);
                c4("Throttle Text",    g_theme.ah_throttle_text);
                c4("Heading Text",     g_theme.ah_heading_text);
                c4("Roll Arc",         g_theme.ah_roll_arc);
                c4("Roll Tick",        g_theme.ah_roll_tick);
                c4("Roll Label",       g_theme.ah_roll_label);
                c4("Roll Pointer",     g_theme.ah_roll_pointer);
                c4("Instrument Border",g_theme.ah_border);
            }

            if (ImGui::CollapsingHeader("MAP")) {
                c4("Tile Placeholder", g_theme.map_tile_placeholder);
                c4("Vehicle Fill",     g_theme.map_vehicle_fill);
                c4("Vehicle Ring",     g_theme.map_vehicle_ring);
                c4("Track",            g_theme.map_track);
                c4("Attribution BG",   g_theme.map_attr_bg);
                c4("Attribution Text", g_theme.map_attr_text);
            }

            if (ImGui::CollapsingHeader("EKF")) {
                c4("EKF Background",   g_theme.ekf_bg);
                c4("EKF Outline",      g_theme.ekf_outline);
                c4("EKF Label",        g_theme.ekf_label);
            }
            ImGui::Unindent(8.0f);
        }

        if (changed)
            apply_global_theme(ImGui::GetStyle());
    }
    ImGui::Spacing();

    section("FONT");

    // ── UI face ───────────────────────────────────────────────────────────────
    //
    // Saved on change and in force from the next frame. A face whose file is
    // missing from this install is listed but cannot be picked.
    {
        const UiFace cur = (UiFace)std::clamp(settings.ui_font, 0, (int)UiFace::Count - 1);
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::BeginCombo("##ui_font", ui_face_name(cur))) {
            for (int i = 0; i < (int)UiFace::Count; ++i) {
                const UiFace face = (UiFace)i;
                ImGui::BeginDisabled(!ui_face_available(face));
                if (ImGui::Selectable(ui_face_name(face), face == cur)) {
                    settings.ui_font = i;
                    ui_face_select(face);
                    settings_save(settings);
                }
                ImGui::EndDisabled();
            }
            ImGui::EndCombo();
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Geist Mono, JetBrains Mono: fixed width. Roboto: proportional, "
                           "fixed-width digits. The console is always JetBrains Mono.");
        ImGui::PopStyleColor();

        // ── Smoothing ─────────────────────────────────────────────────────────
        const bool  can = text_render_subpixel_available();
        const bool  sub = can && settings.text_subpixel;
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float w   = (ImGui::GetContentRegionAvail().x - gap) * 0.5f;
        const auto  set = [&](bool on) {
            settings.text_subpixel = on;
            text_render_set_subpixel(on);
            settings_save(settings);
        };
        ImGui::BeginDisabled(!can);
        if (ui_tab_button("SUBPIXEL##text", { w, 28.0f }, sub) && !sub) set(true);
        ImGui::EndDisabled();
        ImGui::SameLine(0, gap);
        if (ui_tab_button("GREYSCALE##text", { w, 28.0f }, !sub) && sub) set(false);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Subpixel is sharper on most monitors. Use greyscale if letters have "
                           "coloured edges, as on an OLED or a rotated screen.");
        ImGui::PopStyleColor();
    }

    section("CRT EFFECTS");

    // ── CRT effects ───────────────────────────────────────────────────────────
    //
    // Pure decoration, saved on change like the tones below. Each strength is
    // saved on release rather than on every pixel the slider moves. The
    // scanlines take their colour from the box they are in, so there is none
    // to pick.
    {
        auto effect = [&](const char* label, const char* id, bool& on, float& strength) {
            ImGui::PushID(id);
            if (ImGui::Checkbox(label, &on))
                settings_save(settings);
            ImGui::SameLine(150.0f);
            ImGui::BeginDisabled(!on);
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##strength", &strength, 0.0f, 1.0f, "STRENGTH  %.2f");
            if (ImGui::IsItemDeactivatedAfterEdit())
                settings_save(settings);
            ImGui::EndDisabled();
            ImGui::PopID();
        };
        effect("Scanlines",      "crt_lines",    settings.crt_scanlines, settings.crt_scanline_strength);
        effect("Edge darkening", "crt_vignette", settings.crt_vignette,  settings.crt_vignette_strength);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Cosmetic only: scanlines in boxes and buttons, dark edges.");
        ImGui::PopTextWrapPos();
    }

    section("HUD");

    // ── HUD style ─────────────────────────────────────────────────────────────
    //
    // Per view, since what suits a panel a third of the screen wide is not
    // what suits a card in a grid of them. Saved on change, as the tones are.
    {
        auto style_row = [&](const char* label, const char* id, bool& tapes) {
            ImGui::TextUnformatted(label);
            ImGui::SameLine(110.0f);
            int v = tapes ? 1 : 0;
            ImGui::PushID(id);
            bool changed = ImGui::RadioButton("Classic", &v, 0);
            ImGui::SameLine(0, 12);
            changed |= ImGui::RadioButton("Tapes", &v, 1);
            ImGui::PopID();
            if (changed) {
                tapes = (v == 1);
                settings_save(settings);
            }
        };
        style_row("Main view", "hud_main",  settings.hud_tapes_main);
        style_row("Swarm",     "hud_swarm", settings.hud_tapes_swarm);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Classic: attitude ball. Tapes: speed / heading / altitude.");
        ImGui::PopTextWrapPos();
    }

    section("AUDIO");

    // ── Tones ─────────────────────────────────────────────────────────────────
    //
    // Written through to disk on change rather than on some later APPLY: an
    // operator reaching for the mute wants it now and is not going to hunt for
    // a second button, and a mute that did not survive a restart is a mute that
    // will be reached for again.
    {
        bool enabled = settings.audio_enabled;
        if (ImGui::Checkbox("Tones", &enabled)) {
            settings.audio_enabled = enabled;
            audio_set_enabled(enabled);
            settings_save(settings);
        }
        ImGui::SameLine(0, 8);
        ImGui::TextDisabled("success / failure / armed / progress");

        float vol = settings.audio_volume;
        ImGui::BeginDisabled(!enabled);
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderFloat("##audio_vol", &vol, 0.0f, 1.0f, "VOLUME  %.2f")) {
            settings.audio_volume = vol;
            audio_set_volume(vol);
        }
        // Saved on release, not on every pixel the slider moves.
        if (ImGui::IsItemDeactivatedAfterEdit())
            settings_save(settings);

        ImGui::Spacing();
        if (ui_grid_button("TEST##audio", { -1.0f, 0.0f }))
            gcs_tone(GcsTone::Success);
        ImGui::EndDisabled();
    }
}
