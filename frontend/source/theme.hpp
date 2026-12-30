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
#include "imgui.h"
#include <algorithm>
#include <cstring>

// ─────────────────────────────────────────────────────────────────────────────
// theme.hpp — Centralized GCS color and style tokens
//
// Palette: tactical olive (default)
//   Background : dark olive-black  #1B2011 / panels #282E1B
//   Chrome     : header strips #353D25, seams #546638
//   Primary    : amber  #FFC854  (labels, chips, active state)
//   Data       : pale green  #B5FFA4  (live telemetry values)
//   Muted      : olive  #EAFBC7  (field labels, log), #D1DFB6 (disabled text)
//   Danger     : salmon red  #FF9C88
//   Warning    : amber-orange  #FFAE45
//
// Set 20% brighter than first drawn, surfaces and text alike, for use in
// daylight. Two were left out, as brighter would be less readable: the
// near-black lettering on amber plates, and the accepted-command green.
// The amber stops at full red, short of 20%: any further turns it green-yellow.
// ─────────────────────────────────────────────────────────────────────────────

// ── Section 1: Runtime-mutable theme variables ────────────────────────────────
//
// All color tokens live here. The inline functions below are kept so that
// call sites (push/pop style, etc.) do not need to change.

struct ThemeVars {
    // ── Palette ───────────────────────────────────────────────────────────────
    ImVec4 accent             = { 1.000f, 0.784f, 0.331f, 1.0f }; // amber #FFC854 — labels, chips
    ImVec4 col_data           = { 0.710f, 1.000f, 0.644f, 1.0f }; // pale green #B5FFA4 — live values
    // Selection rows, open collapsing headers, scrollbar and slider grabs, the
    // hover wash on fields and tabs — every ImGui shade apply_global_theme
    // used to work out from the accent by fixed per-channel ratios. It is the
    // same brown it always was, now a color a theme can set.
    ImVec4 highlight          = { 0.389f, 0.182f, 0.128f, 1.0f }; // brown #632E21
    // The CRT scanlines (crt_overlay), when they are switched on: the lines
    // are drawn in it, the rolling band in a brightened copy. Amber
    // takes col_data at 0.26 — a phosphor in the theme's own data color. Here
    // that comes out grey, col_data being so pale, so Tactical names its green.
    ImVec4 col_ok             = { 0.710f, 1.000f, 0.644f, 1.0f }; // pale green — nominal state
    ImVec4 col_warning        = { 1.000f, 0.683f, 0.272f, 1.0f }; // amber-orange #FFAE45
    ImVec4 col_error          = { 1.000f, 0.612f, 0.532f, 1.0f }; // salmon red #FF9C88
    ImVec4 col_error_alt      = { 1.000f, 0.725f, 0.649f, 1.0f };
    // Labels, the console log, and every quiet heading. About 12.8:1 on
    // bg_panel, for a screen in daylight, and still a step under body text's
    // 13.6:1. Next to col_data it is the hue that tells label from number.
    ImVec4 col_log            = { 0.918f, 0.985f, 0.779f, 1.0f }; // olive #EAFBC7 — labels/log
    ImVec4 col_armed          = { 1.000f, 0.504f, 0.424f, 1.0f }; // hot salmon red
    ImVec4 col_disarmed       = { 1.000f, 0.784f, 0.331f, 1.0f }; // amber
    // The NO LINK and INTLK LOW blocks: their lettering and outline, on a slab
    // darkened from the same color, or the plate itself under near-black
    // lettering while hovered. Brighter reads better either way.
    ImVec4 col_no_link        = { 0.517f, 0.578f, 0.400f, 1.0f }; // dim olive
    // ImGuiCol_TextDisabled, and everything spoken in that voice: "Waiting for
    // GPS…", empty-list notes, the placeholder under a control nothing has
    // filled in yet. About 10:1 on bg_panel while staying a step below col_log,
    // so the hierarchy of label over aside survives.
    ImVec4 col_no_link_muted  = { 0.818f, 0.875f, 0.713f, 1.0f }; // #D1DFB6
    ImVec4 col_reboot         = { 1.000f, 0.683f, 0.272f, 1.0f }; // amber-orange
    ImVec4 col_active_text    = { 0.055f, 0.067f, 0.043f, 1.0f }; // near-black — text on amber
    ImVec4 col_text_on_dark   = { 1.000f, 1.000f, 1.000f, 1.0f }; // white — text on dark plates (red/olive)
    // Body text — ImGuiCol_Text, so every control and plain line of copy.
    ImVec4 col_text           = { 0.974f, 0.997f, 0.923f, 1.0f }; // bone, olive-tinted

    // ── Backgrounds ───────────────────────────────────────────────────────────
    ImVec4 bg_panel           = { 0.155f, 0.182f, 0.104f, 1.0f }; // #282E1B
    // What the panels are laid out on, and the plates of the map's readouts. The
    // top bar itself is in the side panels' colour: see ui_topbar_bg().
    ImVec4 bg_topbar          = { 0.104f, 0.126f, 0.068f, 1.0f }; // #1B2011
    ImVec4 bg_sidebar_left    = { 0.126f, 0.155f, 0.086f, 1.0f }; // #202816
    ImVec4 bg_video           = { 0.068f, 0.086f, 0.046f, 1.0f }; // #11160C
    ImVec4 bg_map             = { 0.068f, 0.086f, 0.046f, 1.0f };
    ImVec4 bg_child_dark      = { 0.206f, 0.241f, 0.144f, 1.0f }; // #353D25 — header strips
    ImVec4 bg_child_darker    = { 0.138f, 0.167f, 0.092f, 1.0f }; // #232B17 — tiles / wells
    ImVec4 bg_param_list      = { 0.104f, 0.126f, 0.068f, 1.0f };

    // ── Borders ───────────────────────────────────────────────────────────────
    ImVec4 separator          = { 0.292f, 0.348f, 0.208f, 1.0f }; // #4A5935
    ImVec4 border_tab         = { 0.292f, 0.348f, 0.208f, 0.90f };
    ImVec4 border_form        = { 0.292f, 0.348f, 0.208f, 0.70f };
    ImVec4 panel_border       = { 0.330f, 0.400f, 0.221f, 0.95f }; // panel seam lines

    // ── Named buttons ─────────────────────────────────────────────────────────
    ImVec4 btn_arm_base         = { 0.334f, 0.103f, 0.071f, 1.0f };
    ImVec4 btn_disarm_base      = { 0.245f, 0.292f, 0.155f, 1.0f };
    ImVec4 btn_disconnect_base  = { 0.334f, 0.103f, 0.071f, 1.0f };
    ImVec4 btn_disconnect_hov   = { 0.504f, 0.155f, 0.108f, 1.0f };
    ImVec4 btn_stop_base        = { 0.372f, 0.118f, 0.080f, 0.90f };
    ImVec4 btn_stop_hov         = { 0.556f, 0.174f, 0.118f, 1.00f };
    ImVec4 btn_intlk_off_base   = { 0.161f, 0.194f, 0.109f, 1.0f };
    ImVec4 btn_write_base       = { 0.424f, 0.311f, 0.103f, 1.0f };
    ImVec4 btn_write_hov        = { 0.578f, 0.428f, 0.142f, 1.0f };
    ImVec4 btn_tab_active_base  = { 1.000f, 0.784f, 0.331f, 0.88f };
    ImVec4 btn_tab_active_hov   = { 1.000f, 0.796f, 0.367f, 0.95f };

    // ── Plugin rail ───────────────────────────────────────────────────────────
    //
    // The rail wears the same dark olive panels and wells as everything else —
    // only its accent differs. Blue is applied exactly where amber is applied
    // elsewhere: seams, captions and the title strip, nothing more. That marks
    // the column as user code without carving a light hole out of the display.
    //
    // Amber keeps the rail blue too, a deeper one; Blood makes it silver. An
    // engaged button is not themed here either: it borrows col_armed, the same
    // red as the ARMED annunciator, so red means one thing throughout.
    ImVec4 plugin_accent        = { 0.737f, 0.930f, 1.000f, 1.0f }; // #BCEDFF light blue
    // The rail's equivalent of col_log. About 8.6:1, and still well under
    // plugin_accent, so an idle caption does not read as an engaged one.
    ImVec4 plugin_accent_dim    = { 0.593f, 0.828f, 0.960f, 1.0f }; // #97D3F5 idle seams/captions

    // ── Command flash ─────────────────────────────────────────────────────────
    // Accepted is a mid green under light lettering: left darker than the rest.
    ImVec4 flash_accepted_base  = { 0.204f, 0.412f, 0.153f, 0.80f };
    ImVec4 flash_accepted_hov   = { 0.278f, 0.541f, 0.204f, 0.88f };
    ImVec4 flash_rejected_base  = { 0.541f, 0.155f, 0.108f, 1.0f };
    ImVec4 flash_rejected_hov   = { 0.720f, 0.211f, 0.146f, 1.0f };
    ImVec4 flash_pending_base   = { 0.424f, 0.311f, 0.103f, 1.0f };
    ImVec4 flash_pending_hov    = { 0.578f, 0.428f, 0.142f, 1.0f };
    ImVec4 flash_normal_hov     = { 1.000f, 0.784f, 0.331f, 0.14f };
    ImVec4 flash_normal_press   = { 1.000f, 0.784f, 0.331f, 0.26f };

    // ── Artificial horizon ────────────────────────────────────────────────────
    ImVec4 ah_sky            = { 0.272f, 0.372f, 0.443f, 1.000f }; // #455F71
    ImVec4 ah_ground         = { 0.343f, 0.292f, 0.174f, 1.000f }; // #574A2C
    ImVec4 ah_horizon_line   = { 1.000f, 1.000f, 1.000f, 0.950f }; // white
    ImVec4 ah_pitch_ladder   = { 0.866f, 0.913f, 0.842f, 0.800f }; // #DDE9D7
    ImVec4 ah_pitch_label_bg = { 0.068f, 0.086f, 0.046f, 0.000f };
    ImVec4 ah_pitch_label    = { 0.992f, 1.000f, 0.974f, 0.850f };
    ImVec4 ah_crosshair      = { 1.000f, 0.838f, 0.409f, 1.000f }; // #FFD668
    ImVec4 ah_overlay_bg     = { 0.068f, 0.086f, 0.046f, 0.700f };
    ImVec4 ah_airspeed_text  = { 0.710f, 1.000f, 0.644f, 1.000f };
    ImVec4 ah_throttle_text  = { 0.710f, 1.000f, 0.644f, 1.000f };
    ImVec4 ah_heading_text   = { 1.000f, 0.784f, 0.331f, 0.950f };
    // The roll scale is olive rather than the near-white the rest of the ball's
    // chrome uses — it is the one part of the instrument that is scale rather
    // than state, and the palette's own olive says so without dimming it.
    ImVec4 ah_roll_arc       = { 0.847f, 0.931f, 0.673f, 0.650f };  // olive #D8EDAC, see col_log
    ImVec4 ah_roll_tick      = { 0.946f, 1.000f, 0.767f, 0.950f };  // #F1FFC4 — the graduations, brightest
    ImVec4 ah_roll_label     = { 0.899f, 0.984f, 0.720f, 0.920f };  // #E5FBB8
    ImVec4 ah_roll_pointer   = { 1.000f, 0.838f, 0.409f, 0.950f };
    ImVec4 ah_border         = { 0.330f, 0.400f, 0.221f, 0.900f };

    // ── Map ───────────────────────────────────────────────────────────────────
    ImVec4 map_tile_placeholder = { 0.068f, 0.086f, 0.046f, 1.000f };
    ImVec4 map_vehicle_fill     = { 0.710f, 1.000f, 0.644f, 1.000f };
    ImVec4 map_vehicle_ring     = { 1.000f, 0.784f, 0.331f, 0.850f };
    ImVec4 map_track            = { 1.000f, 0.338f, 0.338f, 0.850f }; // red #FF5656 — breadcrumb trail, matches the airframe symbol
    ImVec4 map_attr_bg          = { 0.068f, 0.086f, 0.046f, 0.800f };
    ImVec4 map_attr_text        = { 0.918f, 0.985f, 0.779f, 0.850f }; // olive, see col_log

    // ── EKF ───────────────────────────────────────────────────────────────────
    ImVec4 ekf_bg      = { 0.138f, 0.167f, 0.092f, 1.000f };
    ImVec4 ekf_outline = { 0.292f, 0.348f, 0.208f, 0.900f };
    ImVec4 ekf_label   = { 0.918f, 0.985f, 0.779f, 0.900f }; // olive, see col_log
};

// Single runtime-mutable instance — all color functions read from here.
inline ThemeVars g_theme;

// ThemeVars is nothing but ImVec4s, so two themes are equal exactly when their
// bytes are — which is how the theme panel tells an edited theme from a saved one.
static_assert(sizeof(ThemeVars) % sizeof(ImVec4) == 0, "ThemeVars must hold only ImVec4 fields");
inline bool theme_equal(const ThemeVars& a, const ThemeVars& b)
{
    return std::memcmp(&a, &b, sizeof(ThemeVars)) == 0;
}

// ── Section 2: Color accessor functions ──────────────────────────────────────
// Thin wrappers so all call sites compile without change.

inline ImVec4 accent_col()        { return g_theme.accent; }
inline ImVec4 panel_bg()          { return g_theme.bg_panel; }

inline ImVec4 bg_topbar()         { return g_theme.bg_topbar; }
inline ImVec4 bg_sidebar_left()   { return g_theme.bg_sidebar_left; }
inline ImVec4 bg_video()          { return g_theme.bg_video; }
inline ImVec4 bg_map()            { return g_theme.bg_map; }
inline ImVec4 bg_child_dark()     { return g_theme.bg_child_dark; }
inline ImVec4 bg_child_darker()   { return g_theme.bg_child_darker; }
inline ImVec4 bg_param_list()     { return g_theme.bg_param_list; }

inline ImVec4 col_separator()     { return g_theme.separator; }
inline ImVec4 col_border_tab()    { return g_theme.border_tab; }
inline ImVec4 col_border_form()   { return g_theme.border_form; }

// Panel seam line color — replaces the old COL32_PANEL_BORDER constexpr.
inline ImU32  col32_panel_border()
{
    return ImGui::ColorConvertFloat4ToU32(g_theme.panel_border);
}

inline ImVec4 col_armed()         { return g_theme.col_armed; }
inline ImVec4 col_disarmed()      { return g_theme.col_disarmed; }
inline ImVec4 col_no_link()       { return g_theme.col_no_link; }
inline ImVec4 col_no_link_muted() { return g_theme.col_no_link_muted; }
inline ImVec4 col_error()         { return g_theme.col_error; }
inline ImVec4 col_error_alt()     { return g_theme.col_error_alt; }
inline ImVec4 col_ok()            { return g_theme.col_ok; }
inline ImVec4 col_data()          { return g_theme.col_data; }
inline ImVec4 col_warning()       { return g_theme.col_warning; }
inline ImVec4 col_reboot()        { return g_theme.col_reboot; }
inline ImVec4 col_active_text()   { return g_theme.col_active_text; }
inline ImVec4 col_text_on_dark()  { return g_theme.col_text_on_dark; }
inline ImVec4 col_log()           { return g_theme.col_log; }

// ── Section 3: Computed colors (derived from palette) ────────────────────────

inline ImVec4 col_battery(float frac)
{
    if (frac > 0.4f) return g_theme.col_disarmed;
    if (frac > 0.2f) return g_theme.col_warning;
    return g_theme.col_error;
}

// A red accent, as Blood's: it cannot also be what trouble is drawn in.
inline bool theme_accent_is_red()
{
    return g_theme.accent.x > 0.7f && g_theme.accent.y < 0.3f;
}

inline ImVec4 col_status_severity(int severity)
{
    if (severity <= 2) return g_theme.col_error;
    // The shades below come from the accent, which on a red one would dress a
    // plain notice as an emergency.
    if (theme_accent_is_red()) {
        if (severity == 3) return g_theme.col_error;
        if (severity == 4) return g_theme.col_warning;
        if (severity == 5) return g_theme.col_data;
        return g_theme.col_log;
    }
    if (severity == 3) return { g_theme.col_warning.x, g_theme.col_warning.y * 0.82f, 0.0f, 1.0f };
    if (severity == 4) return { g_theme.accent.x, g_theme.accent.y * 1.09f, 0.0f, 1.0f };
    if (severity == 5) return g_theme.accent;
    return g_theme.col_log;
}

// ── Section 4: Named button color accessors ───────────────────────────────────

inline ImVec4 btn_arm_base()           { return g_theme.btn_arm_base; }
inline ImVec4 btn_disarm_base()        { return g_theme.btn_disarm_base; }
inline ImVec4 btn_disconnect_base()    { return g_theme.btn_disconnect_base; }
inline ImVec4 btn_disconnect_hov()     { return g_theme.btn_disconnect_hov; }
inline ImVec4 btn_stop_base()          { return g_theme.btn_stop_base; }
inline ImVec4 btn_stop_hov()           { return g_theme.btn_stop_hov; }
inline ImVec4 btn_intlk_off_base()     { return g_theme.btn_intlk_off_base; }
inline ImVec4 btn_write_base()         { return g_theme.btn_write_base; }
inline ImVec4 btn_write_hov()          { return g_theme.btn_write_hov; }
inline ImVec4 btn_tab_active_base()    { return g_theme.btn_tab_active_base; }
inline ImVec4 btn_tab_active_hov()     { return g_theme.btn_tab_active_hov; }

// ── Plugin rail ──────────────────────────────────────────────────────────────

inline ImVec4 plugin_accent()       { return g_theme.plugin_accent; }
inline ImVec4 plugin_accent_dim()   { return g_theme.plugin_accent_dim; }

// An engaged plugin button wears the ARMED red, but washed back over the panel
// rather than laid on solid: the annunciator is the one that has to win the
// room when the vehicle is armed, and a rail of full-strength plates would
// argue with it. Hover firms the plate up without ever reaching the slab.
inline ImVec4 btn_plugin_engaged_base()
{
    ImVec4 red = g_theme.col_armed;
    red.w *= 0.52f;
    return red;
}
inline ImVec4 btn_plugin_engaged_hov()
{
    ImVec4 red = g_theme.col_armed;
    red.w *= 0.66f;
    return red;
}

// ── Section 5: Built-in theme factories ──────────────────────────────────────

// Retro Amber — the original phosphor-terminal palette (amber on warm black).
inline ThemeVars retro_amber_theme_vars()
{
    ThemeVars t;
    // Body text and the plugin rail's blue: the shades Tactical had before it was
    // brightened for daylight. On near-black they did not need it.
    t.col_text               = { 0.812f, 0.831f, 0.769f, 1.0f };
    t.plugin_accent          = { 0.614f, 0.837f, 0.951f, 1.0f }; // #9DD5F3
    t.plugin_accent_dim      = { 0.494f, 0.690f, 0.800f, 1.0f }; // #7EB0CC

    t.accent                 = { 1.0f,  0.69f, 0.0f,  1.0f }; // bright amber #FFB000
    t.col_data               = { 1.0f,  0.82f, 0.15f, 1.0f }; // gold — telemetry values
    t.highlight              = { 0.350f, 0.145f, 0.0f, 1.0f }; // rust — selection, scrollbars
    t.col_ok                 = { 1.0f,  0.85f, 0.18f, 1.0f }; // bright gold — OK/good state
    t.col_warning            = { 1.0f,  0.55f, 0.0f,  1.0f }; // orange-amber
    t.col_error              = { 1.0f,  0.10f, 0.20f, 1.0f }; // hot red
    t.col_error_alt          = { 1.0f,  0.22f, 0.30f, 1.0f };
    t.col_log                = { 0.72f, 0.46f, 0.0f,  1.0f }; // dim amber — console log
    t.col_armed              = { 1.0f,  0.10f, 0.20f, 1.0f }; // hot red
    t.col_disarmed           = { 1.0f,  0.69f, 0.0f,  1.0f }; // amber
    t.col_no_link            = { 0.80f, 0.50f, 0.0f,  1.0f }; // dim amber
    t.col_no_link_muted      = { 0.42f, 0.26f, 0.0f,  1.0f };
    t.col_reboot             = { 1.0f,  0.60f, 0.0f,  1.0f }; // amber-orange
    t.col_active_text        = { 0.06f, 0.03f, 0.00f, 1.0f };
    t.col_text_on_dark       = { 1.00f, 0.87f, 0.65f, 1.0f }; // dark — text on bright bg

    // ── Backgrounds ───────────────────────────────────────────────────────────
    t.bg_panel               = { 0.05f, 0.03f, 0.00f, 1.0f };
    t.bg_topbar              = { 0.04f, 0.02f, 0.00f, 1.0f };
    t.bg_sidebar_left        = { 0.05f, 0.03f, 0.01f, 1.0f };
    t.bg_video               = { 0.03f, 0.02f, 0.00f, 1.0f };
    t.bg_map                 = { 0.04f, 0.02f, 0.00f, 1.0f };
    t.bg_child_dark          = { 0.07f, 0.04f, 0.01f, 1.0f };
    t.bg_child_darker        = { 0.05f, 0.03f, 0.01f, 1.0f };
    t.bg_param_list          = { 0.04f, 0.02f, 0.00f, 1.0f };

    // ── Borders ───────────────────────────────────────────────────────────────
    t.separator              = { 0.62f, 0.38f, 0.0f,  1.0f };
    t.border_tab             = { 0.68f, 0.42f, 0.0f,  0.75f };
    t.border_form            = { 0.55f, 0.34f, 0.0f,  0.65f };
    t.panel_border           = { 0.608f, 0.373f, 0.0f, 0.784f }; // panel seam lines

    // ── Named buttons ─────────────────────────────────────────────────────────
    t.btn_arm_base           = { 0.55f, 0.04f, 0.10f, 1.0f };
    t.btn_disarm_base        = { 0.38f, 0.23f, 0.0f,  1.0f };
    t.btn_disconnect_base    = { 0.38f, 0.04f, 0.08f, 1.0f };
    t.btn_disconnect_hov     = { 0.55f, 0.08f, 0.14f, 1.0f };
    t.btn_stop_base          = { 0.50f, 0.04f, 0.08f, 0.85f };
    t.btn_stop_hov           = { 0.72f, 0.08f, 0.14f, 1.00f };
    t.btn_intlk_off_base     = { 0.10f, 0.06f, 0.01f, 1.0f };
    t.btn_write_base         = { 0.38f, 0.24f, 0.0f,  1.0f };
    t.btn_write_hov          = { 0.55f, 0.35f, 0.0f,  1.0f };
    t.btn_tab_active_base    = { 1.0f,  0.75f, 0.0f,  0.70f };
    t.btn_tab_active_hov     = { 1.0f,  0.75f, 0.0f,  0.80f };

    // ── Command flash ─────────────────────────────────────────────────────────
    t.flash_accepted_base    = { 0.08f, 0.52f, 0.16f, 0.72f }; // semi-transparent green
    t.flash_accepted_hov     = { 0.12f, 0.68f, 0.22f, 0.80f };
    t.flash_rejected_base    = { 0.65f, 0.06f, 0.12f, 1.0f };
    t.flash_rejected_hov     = { 0.82f, 0.10f, 0.18f, 1.0f };
    t.flash_pending_base     = { 0.50f, 0.30f, 0.0f,  1.0f };
    t.flash_pending_hov      = { 0.68f, 0.42f, 0.0f,  1.0f };
    t.flash_normal_hov       = { 1.0f,  0.69f, 0.0f,  0.14f };
    t.flash_normal_press     = { 1.0f,  0.69f, 0.0f,  0.24f };

    // ── Artificial horizon ────────────────────────────────────────────────────
    t.ah_sky                 = { 0.000f, 0.000f, 0.000f, 0.000f };
    t.ah_ground              = { 0.314f, 0.180f, 0.000f, 0.784f };
    t.ah_horizon_line        = { 1.000f, 0.690f, 0.000f, 0.902f };
    t.ah_pitch_ladder        = { 0.824f, 0.529f, 0.000f, 0.627f };
    t.ah_pitch_label_bg      = { 0.047f, 0.027f, 0.004f, 0.431f };
    t.ah_pitch_label         = { 0.902f, 0.580f, 0.000f, 0.784f };
    t.ah_crosshair           = { 1.000f, 0.690f, 0.000f, 1.000f };
    t.ah_overlay_bg          = { 0.047f, 0.027f, 0.004f, 0.725f };
    t.ah_airspeed_text       = { 1.000f, 0.690f, 0.000f, 1.000f };
    t.ah_throttle_text       = { 1.000f, 0.824f, 0.235f, 1.000f };
    t.ah_heading_text        = { 1.000f, 0.784f, 0.392f, 0.902f };
    t.ah_roll_arc            = { 0.804f, 0.478f, 0.000f, 0.700f };
    t.ah_roll_tick           = { 1.000f, 0.647f, 0.075f, 0.950f };
    t.ah_roll_label          = { 0.949f, 0.596f, 0.043f, 0.920f };
    t.ah_roll_pointer        = { 1.000f, 0.824f, 0.157f, 0.902f };
    t.ah_border              = { 0.588f, 0.353f, 0.000f, 0.608f };

    // ── Map ───────────────────────────────────────────────────────────────────
    t.map_tile_placeholder   = { 0.047f, 0.027f, 0.004f, 1.000f };
    t.map_vehicle_fill       = { 1.000f, 0.690f, 0.000f, 1.000f };
    t.map_vehicle_ring       = { 1.000f, 0.824f, 0.235f, 0.824f };
    t.map_track              = { 1.000f, 0.690f, 0.000f, 0.550f };
    t.map_attr_bg            = { 0.047f, 0.027f, 0.004f, 0.784f };
    t.map_attr_text          = { 0.824f, 0.529f, 0.000f, 0.784f };

    // ── EKF ───────────────────────────────────────────────────────────────────
    t.ekf_bg                 = { 0.047f, 0.027f, 0.004f, 1.000f };
    t.ekf_outline            = { 0.549f, 0.333f, 0.000f, 0.706f };
    t.ekf_label              = { 0.902f, 0.580f, 0.000f, 0.784f };

    return t;
}

// Blood: crimson stamped on near-black, after blood-lang.org. The surfaces are
// all but neutral and the text is bone and grey; red is kept for the accent.
//
// The accent being red, red alone cannot mean trouble. So what is well is bone,
// DISARMED included, warnings are gold and errors coral, and ARMED is the one
// state that wears the red.
inline ThemeVars blood_theme_vars()
{
    ThemeVars t;

    // ── Palette ─────────────────────────────────────────────────────────────────
    t.accent               = { 1.000f, 0.231f, 0.329f, 1.000f }; // #FF3B54 crimson, a step up from the plate's so it reads as text
    t.col_data             = { 0.961f, 0.937f, 0.922f, 1.000f }; // #F5EFEB bone, live values
    t.highlight            = { 0.290f, 0.059f, 0.106f, 1.000f }; // #4A0F1B oxblood, selection and scrollbars
    t.col_ok               = { 0.937f, 0.894f, 0.867f, 1.000f }; // #EFE4DD bone too: what is well stays quiet
    t.col_warning          = { 1.000f, 0.745f, 0.290f, 1.000f }; // #FFBE4A gold
    t.col_error            = { 1.000f, 0.557f, 0.380f, 1.000f }; // #FF8E61 coral, well clear of the accent
    t.col_error_alt        = { 1.000f, 0.655f, 0.518f, 1.000f }; // #FFA784
    t.col_log              = { 0.722f, 0.690f, 0.675f, 1.000f }; // #B8B0AC warm grey, labels and log
    t.col_armed            = { 1.000f, 0.165f, 0.278f, 1.000f }; // #FF2A47 the hottest red here
    t.col_disarmed         = { 0.902f, 0.863f, 0.835f, 1.000f }; // #E6DCD5 bone, so that ARMED is a change of colour
    t.col_no_link          = { 0.541f, 0.502f, 0.486f, 1.000f }; // #8A807C
    t.col_no_link_muted    = { 0.627f, 0.592f, 0.576f, 1.000f }; // #A09793
    t.col_reboot           = { 1.000f, 0.745f, 0.290f, 1.000f }; // #FFBE4A
    t.col_active_text      = { 0.047f, 0.035f, 0.035f, 1.000f }; // #0C0909 near-black, text on crimson
    t.col_text_on_dark     = { 1.000f, 1.000f, 1.000f, 1.000f }; // #FFFFFF
    t.col_text             = { 0.929f, 0.910f, 0.894f, 1.000f }; // #EDE8E4

    // ── Backgrounds ─────────────────────────────────────────────────────────────
    t.bg_panel             = { 0.078f, 0.071f, 0.071f, 1.000f }; // #141212
    t.bg_topbar            = { 0.047f, 0.043f, 0.043f, 1.000f }; // #0C0B0B
    t.bg_sidebar_left      = { 0.067f, 0.063f, 0.063f, 1.000f }; // #111010
    t.bg_video             = { 0.031f, 0.027f, 0.027f, 1.000f }; // #080707
    t.bg_map               = { 0.031f, 0.027f, 0.027f, 1.000f }; // #080707
    t.bg_child_dark        = { 0.137f, 0.118f, 0.118f, 1.000f }; // #231E1E header strips
    t.bg_child_darker      = { 0.098f, 0.086f, 0.086f, 1.000f }; // #191616 tiles and wells
    t.bg_param_list        = { 0.059f, 0.051f, 0.051f, 1.000f }; // #0F0D0D

    // ── Borders ─────────────────────────────────────────────────────────────────
    t.separator            = { 0.263f, 0.220f, 0.220f, 1.000f }; // #433838
    t.border_tab           = { 0.263f, 0.220f, 0.220f, 0.900f }; // #433838
    t.border_form          = { 0.263f, 0.220f, 0.220f, 0.700f }; // #433838
    t.panel_border         = { 0.298f, 0.239f, 0.243f, 0.950f }; // #4C3D3E

    // ── Named buttons ───────────────────────────────────────────────────────────
    t.btn_arm_base         = { 0.431f, 0.059f, 0.125f, 1.000f }; // #6E0F20
    t.btn_disarm_base      = { 0.227f, 0.200f, 0.196f, 1.000f }; // #3A3332
    t.btn_disconnect_base  = { 0.306f, 0.051f, 0.098f, 1.000f }; // #4E0D19
    t.btn_disconnect_hov   = { 0.478f, 0.078f, 0.157f, 1.000f }; // #7A1428
    t.btn_stop_base        = { 0.361f, 0.059f, 0.118f, 0.900f }; // #5C0F1E
    t.btn_stop_hov         = { 0.541f, 0.090f, 0.180f, 1.000f }; // #8A172E
    t.btn_intlk_off_base   = { 0.118f, 0.102f, 0.102f, 1.000f }; // #1E1A1A the plain button plate
    t.btn_write_base       = { 0.122f, 0.231f, 0.369f, 1.000f }; // #1F3B5E steel blue, red's opposite: sends a value
    t.btn_write_hov        = { 0.176f, 0.333f, 0.529f, 1.000f }; // #2D5587
    t.btn_tab_active_base  = { 0.941f, 0.169f, 0.294f, 1.000f }; // #F02B4B the stamp: bright enough for near-black lettering
    t.btn_tab_active_hov   = { 1.000f, 0.290f, 0.384f, 1.000f }; // #FF4A62

    // ── Plugin rail: silver here, a blue being the one colour out of place ──────
    t.plugin_accent        = { 0.827f, 0.855f, 0.878f, 1.000f }; // #D3DAE0
    t.plugin_accent_dim    = { 0.639f, 0.675f, 0.706f, 1.000f }; // #A3ACB4

    // ── Command flash ───────────────────────────────────────────────────────────
    t.flash_accepted_base  = { 0.184f, 0.420f, 0.227f, 0.800f }; // #2F6B3A green, as on every theme
    t.flash_accepted_hov   = { 0.243f, 0.541f, 0.298f, 0.880f }; // #3E8A4C
    t.flash_rejected_base  = { 0.604f, 0.090f, 0.188f, 1.000f }; // #9A1730
    t.flash_rejected_hov   = { 0.761f, 0.122f, 0.243f, 1.000f }; // #C21F3E
    t.flash_pending_base   = { 0.165f, 0.314f, 0.502f, 1.000f }; // #2A5080 the same blue, lit: sent, not yet answered
    t.flash_pending_hov    = { 0.216f, 0.416f, 0.651f, 1.000f }; // #376AA6
    t.flash_normal_hov     = { 1.000f, 0.231f, 0.329f, 0.160f }; // #FF3B54
    t.flash_normal_press   = { 1.000f, 0.231f, 0.329f, 0.300f }; // #FF3B54

    // ── Artificial horizon: slate over oxblood, sand for the aircraft ───────────
    t.ah_sky               = { 0.243f, 0.275f, 0.314f, 1.000f }; // #3E4650
    t.ah_ground            = { 0.298f, 0.102f, 0.133f, 1.000f }; // #4C1A22
    t.ah_horizon_line      = { 1.000f, 1.000f, 1.000f, 0.950f }; // #FFFFFF
    t.ah_pitch_ladder      = { 0.902f, 0.863f, 0.847f, 0.800f }; // #E6DCD8
    t.ah_pitch_label_bg    = { 0.031f, 0.027f, 0.027f, 0.000f }; // #080707
    t.ah_pitch_label       = { 0.980f, 0.961f, 0.949f, 0.850f }; // #FAF5F2
    t.ah_crosshair         = { 1.000f, 0.831f, 0.541f, 1.000f }; // #FFD48A
    t.ah_overlay_bg        = { 0.031f, 0.027f, 0.027f, 0.700f }; // #080707
    t.ah_airspeed_text     = { 0.961f, 0.937f, 0.922f, 1.000f }; // #F5EFEB
    t.ah_throttle_text     = { 0.961f, 0.937f, 0.922f, 1.000f }; // #F5EFEB
    t.ah_heading_text      = { 1.000f, 0.353f, 0.431f, 1.000f }; // #FF5A6E
    t.ah_roll_arc          = { 0.812f, 0.769f, 0.749f, 0.650f }; // #CFC4BF
    t.ah_roll_tick         = { 0.961f, 0.937f, 0.922f, 0.950f }; // #F5EFEB
    t.ah_roll_label        = { 0.902f, 0.863f, 0.847f, 0.920f }; // #E6DCD8
    t.ah_roll_pointer      = { 1.000f, 0.831f, 0.541f, 0.950f }; // #FFD48A
    t.ah_border            = { 0.298f, 0.239f, 0.243f, 0.900f }; // #4C3D3E

    // ── Map ─────────────────────────────────────────────────────────────────────
    t.map_tile_placeholder = { 0.031f, 0.027f, 0.027f, 1.000f }; // #080707
    t.map_vehicle_fill     = { 0.961f, 0.937f, 0.922f, 1.000f }; // #F5EFEB
    t.map_vehicle_ring     = { 0.929f, 0.137f, 0.267f, 0.900f }; // #ED2344
    t.map_track            = { 1.000f, 0.231f, 0.329f, 0.850f }; // #FF3B54
    t.map_attr_bg          = { 0.031f, 0.027f, 0.027f, 0.800f }; // #080707
    t.map_attr_text        = { 0.722f, 0.690f, 0.675f, 0.850f }; // #B8B0AC

    // ── EKF ─────────────────────────────────────────────────────────────────────
    t.ekf_bg               = { 0.098f, 0.086f, 0.086f, 1.000f }; // #191616
    t.ekf_outline          = { 0.263f, 0.220f, 0.220f, 0.900f }; // #433838
    t.ekf_label            = { 0.722f, 0.690f, 0.675f, 0.900f }; // #B8B0AC

    return t;
}

// Gruvbox Light — morhetz's palette, mapped by role: bg0 panels, bg1 bars and
// header strips, bg0_h wells and fields, fg1 ink; the "faded" accents, which
// are the ones gruvbox itself uses on a light background. Orange is the accent
// (5.4:1 on bg0), blue the live data, red danger, purple the plugin rail.
// Kept faithful at a cost: gruvbox's yellow (warnings) is 3.3:1 on bg0 and its
// green (OK) 4.3:1 — the palette's own, under the 4.5:1 the rest clears.
//
// Being light changes a few derived shades too — see theme_is_light().
inline ThemeVars gruvbox_light_theme_vars()
{
    ThemeVars t;

    // ── Palette ───────────────────────────────────────────────────────────────
    t.accent            = { 0.686f, 0.227f, 0.012f, 1.0f }; // orange        #AF3A03
    t.highlight         = { 0.835f, 0.769f, 0.631f, 1.0f }; // bg2 — selection, scrollbars
    t.col_data          = { 0.027f, 0.400f, 0.471f, 1.0f }; // blue          #076678
    t.col_ok            = { 0.475f, 0.455f, 0.055f, 1.0f }; // green         #79740E
    t.col_warning       = { 0.710f, 0.463f, 0.078f, 1.0f }; // yellow        #B57614
    t.col_error         = { 0.616f, 0.000f, 0.024f, 1.0f }; // red           #9D0006
    t.col_error_alt     = { 0.800f, 0.141f, 0.114f, 1.0f }; // neutral red
    t.col_log           = { 0.314f, 0.286f, 0.271f, 1.0f }; // fg2 — labels/log
    t.col_armed         = { 0.616f, 0.000f, 0.024f, 1.0f };
    t.col_disarmed      = { 0.686f, 0.227f, 0.012f, 1.0f };
    t.col_no_link       = { 0.486f, 0.435f, 0.392f, 1.0f }; // fg4
    t.col_no_link_muted = { 0.400f, 0.361f, 0.329f, 1.0f }; // fg3
    t.col_reboot        = { 0.710f, 0.463f, 0.078f, 1.0f };
    t.col_active_text   = { 0.976f, 0.961f, 0.843f, 1.0f }; // bg0_h — text on the accent
    t.col_text_on_dark  = { 0.976f, 0.961f, 0.843f, 1.0f };
    t.col_text          = { 0.235f, 0.220f, 0.212f, 1.0f }; // fg1           #3C3836

    // ── Backgrounds ───────────────────────────────────────────────────────────
    t.bg_panel          = { 0.984f, 0.945f, 0.780f, 1.0f }; // bg0
    t.bg_topbar         = { 0.922f, 0.859f, 0.698f, 1.0f }; // bg1
    t.bg_sidebar_left   = { 0.949f, 0.898f, 0.737f, 1.0f }; // bg0_s
    t.bg_video          = { 0.835f, 0.769f, 0.631f, 1.0f }; // bg2
    t.bg_map            = { 0.835f, 0.769f, 0.631f, 1.0f };
    t.bg_child_dark     = { 0.922f, 0.859f, 0.698f, 1.0f }; // bg1 — header strips
    t.bg_child_darker   = { 0.976f, 0.961f, 0.843f, 1.0f }; // bg0_h — tiles / wells
    t.bg_param_list     = { 0.976f, 0.961f, 0.843f, 1.0f };

    // ── Borders ───────────────────────────────────────────────────────────────
    t.separator         = { 0.741f, 0.682f, 0.576f, 1.0f }; // bg3
    t.border_tab        = { 0.741f, 0.682f, 0.576f, 0.90f };
    t.border_form       = { 0.741f, 0.682f, 0.576f, 0.70f };
    t.panel_border      = { 0.659f, 0.600f, 0.518f, 0.95f }; // bg4

    // ── Named buttons ─────────────────────────────────────────────────────────
    t.btn_arm_base         = { 0.616f, 0.000f, 0.024f, 1.0f };
    t.btn_disarm_base      = { 0.400f, 0.361f, 0.329f, 1.0f };
    t.btn_disconnect_base  = { 0.616f, 0.000f, 0.024f, 1.0f };
    t.btn_disconnect_hov   = { 0.800f, 0.141f, 0.114f, 1.0f };
    t.btn_stop_base        = { 0.616f, 0.000f, 0.024f, 1.0f };
    t.btn_stop_hov         = { 0.800f, 0.141f, 0.114f, 1.0f };
    t.btn_intlk_off_base   = { 0.976f, 0.961f, 0.843f, 1.0f }; // the plain button plate — bg0_h
    t.btn_write_base       = { 0.686f, 0.227f, 0.012f, 1.0f };
    t.btn_write_hov        = { 0.839f, 0.365f, 0.055f, 1.0f };
    t.btn_tab_active_base  = { 0.686f, 0.227f, 0.012f, 0.95f };
    t.btn_tab_active_hov   = { 0.839f, 0.365f, 0.055f, 1.0f };

    // ── Plugin rail ───────────────────────────────────────────────────────────
    t.plugin_accent        = { 0.561f, 0.247f, 0.443f, 1.0f }; // purple
    t.plugin_accent_dim    = { 0.694f, 0.384f, 0.525f, 1.0f };

    // ── Command flash ─────────────────────────────────────────────────────────
    t.flash_accepted_base  = { 0.475f, 0.455f, 0.055f, 1.0f };
    t.flash_accepted_hov   = { 0.596f, 0.592f, 0.102f, 1.0f };
    t.flash_rejected_base  = { 0.616f, 0.000f, 0.024f, 1.0f };
    t.flash_rejected_hov   = { 0.800f, 0.141f, 0.114f, 1.0f };
    t.flash_pending_base   = { 0.710f, 0.463f, 0.078f, 1.0f };
    t.flash_pending_hov    = { 0.843f, 0.600f, 0.129f, 1.0f };
    t.flash_normal_hov     = { 0.686f, 0.227f, 0.012f, 0.10f };
    t.flash_normal_press   = { 0.686f, 0.227f, 0.012f, 0.22f };

    // ── Artificial horizon — gruvbox blue over a warm brown, bg0_h marks ─────
    t.ah_sky            = { 0.271f, 0.522f, 0.533f, 1.0f };
    t.ah_ground         = { 0.561f, 0.416f, 0.263f, 1.0f };
    t.ah_horizon_line   = { 0.976f, 0.961f, 0.843f, 0.950f };
    t.ah_pitch_ladder   = { 0.976f, 0.961f, 0.843f, 0.850f };
    t.ah_pitch_label_bg = { 0.235f, 0.220f, 0.212f, 0.000f };
    t.ah_pitch_label    = { 0.976f, 0.961f, 0.843f, 0.900f };
    t.ah_crosshair      = { 0.980f, 0.741f, 0.184f, 1.0f };             // bright yellow
    t.ah_overlay_bg     = { 0.976f, 0.961f, 0.843f, 0.850f };
    t.ah_airspeed_text  = { 0.027f, 0.400f, 0.471f, 1.0f };
    t.ah_throttle_text  = { 0.027f, 0.400f, 0.471f, 1.0f };
    t.ah_heading_text   = { 0.686f, 0.227f, 0.012f, 1.0f };
    t.ah_roll_arc       = { 0.976f, 0.961f, 0.843f, 0.700f };
    t.ah_roll_tick      = { 0.976f, 0.961f, 0.843f, 0.950f };
    t.ah_roll_label     = { 0.976f, 0.961f, 0.843f, 0.920f };
    t.ah_roll_pointer   = { 0.980f, 0.741f, 0.184f, 0.950f };
    t.ah_border         = { 0.659f, 0.600f, 0.518f, 0.900f };

    // ── Map — bright marks for the imagery, light chrome over it ─────────────
    t.map_tile_placeholder = { 0.835f, 0.769f, 0.631f, 1.0f };
    t.map_vehicle_fill     = { 0.027f, 0.400f, 0.471f, 1.0f };
    t.map_vehicle_ring     = { 0.980f, 0.741f, 0.184f, 0.900f };
    t.map_track            = { 0.800f, 0.141f, 0.114f, 0.850f };
    t.map_attr_bg          = { 0.976f, 0.961f, 0.843f, 0.800f };
    t.map_attr_text        = { 0.314f, 0.286f, 0.271f, 1.0f };

    // ── EKF ───────────────────────────────────────────────────────────────────
    t.ekf_bg      = { 0.976f, 0.961f, 0.843f, 1.0f };
    t.ekf_outline = { 0.741f, 0.682f, 0.576f, 0.900f };
    t.ekf_label   = { 0.314f, 0.286f, 0.271f, 1.0f };

    return t;
}

// True when the panel is light. The handful of shades worked out from a base
// rather than set — the scrollbar trough, input fields, the highlight's
// emphasis steps, the ink on plates — are tuned for dark panels, and go the
// other way on a light one. Every dark theme takes exactly the old path.
inline bool theme_is_light()
{
    const ImVec4& b = g_theme.bg_panel;
    return 0.2126f * b.x + 0.7152f * b.y + 0.0722f * b.z > 0.5f;
}

// ── The look: shape and surface ──────────────────────────────────────────────
//
// Two choices apart from the colours and from each other, so any theme can be
// worn in all four ways:
//   Simple / Rounded — Simple is square and seamed. Rounded, the default,
//     rounds the controls and sets each panel as a card on the backdrop.
//     The colours and line weights are the same in both.
//   Solid / Glass (the default) — whether what floats over the rest of the app (dialogs,
//     menus, tooltips, the map's instruments) is filled, or is a pane of
//     frosted glass (components/others/glass.hpp).
//
// Everything that shapes a box asks one of these, and in Simple they all answer
// with what was always there: 0, square.

inline bool g_ui_rounded  = true;    // AppSettings::rounded
inline bool g_ui_glass    = true;    // AppSettings::glass
inline bool g_ui_glass_ok = false;   // this driver can draw glass: glass_init()

// Set by the sliders under the switches. The defaults, and AppSettings' too.
inline constexpr float UI_RADIUS_DEFAULT = 4.0f,  UI_RADIUS_MIN = 2.0f, UI_RADIUS_MAX = 12.0f;
inline constexpr float UI_BLUR_DEFAULT   = 0.20f;                              // 0..1; 0 is clear
inline constexpr float UI_CLEAR_DEFAULT  = 0.40f, UI_CLEAR_MAX = 0.90f;        // a dialog's
inline constexpr float UI_EDGE_DEFAULT   = 0.60f;                              // 0..1; 0 is flat
inline float g_ui_radius = UI_RADIUS_DEFAULT;   // AppSettings::corner_radius, a button's in px
inline float g_ui_blur   = UI_BLUR_DEFAULT;     // AppSettings::glass_blur
inline float g_ui_clear  = UI_CLEAR_DEFAULT;    // AppSettings::glass_transparency
inline float g_ui_edge   = UI_EDGE_DEFAULT;     // AppSettings::glass_refraction

inline bool ui_rounded() { return g_ui_rounded; }
inline bool ui_glass()  { return g_ui_glass && g_ui_glass_ok; }

// The bigger the box the rounder, in proportion to the buttons: with those at
// 6 px, the rest are 8, 10 and 14.
inline float ui_round_control() { return g_ui_rounded ? g_ui_radius : 0.0f; }   // buttons, fields
inline float ui_round_tile()    { return ui_round_control() *  8.0f / 6.0f; }   // readouts, cards in a panel
inline float ui_round_panel()   { return ui_round_control() * 10.0f / 6.0f; }   // the panels, tooltips
inline float ui_round_dialog()  { return ui_round_control() * 14.0f / 6.0f; }

// The space between two panels, half of it given up by each.
inline float ui_panel_gap()     { return g_ui_rounded ?  6.0f : 0.0f; }

// `a` and `b` mixed, `k` of the way to `b`, with `a`'s alpha.
inline ImVec4 ui_mix(const ImVec4& a, const ImVec4& b, float k)
{
    return { a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k, a.w };
}

// The top bar: the side panels' own ground, what shows between their buttons.
inline ImVec4 ui_topbar_bg() { return g_theme.bg_sidebar_left; }

// What a popup's window is filled with: nothing when glass is painted under it.
inline ImVec4 ui_popup_bg(ImVec4 solid)
{
    if (ui_glass()) solid.w = 0.0f;
    return solid;
}

// ── Section 6: Global ImGui style application ────────────────────────────────
// Call once at startup and whenever g_theme or the look changes.

inline void apply_global_theme(ImGuiStyle& s)
{
    s.WindowRounding    = ui_round_panel();    // tooltips too
    s.ChildRounding     = ui_round_tile();
    s.PopupRounding     = ui_round_panel();    // menus and combos; dialogs push their own
    s.FrameRounding     = ui_round_control();
    s.ScrollbarRounding = ui_round_control();
    s.GrabRounding      = ui_round_control();
    s.TabRounding       = ui_round_control();
    s.WindowBorderSize  = 1.0f;
    s.FrameBorderSize   = 1.0f;   // every control reads as a boxed cell
    s.ScrollbarSize     = 10.0f;
    s.FramePadding      = { 6.0f, 4.0f };

    const ImVec4& a  = g_theme.accent;
    const ImVec4& bg = g_theme.bg_panel;
    const ImVec4& sp = g_theme.separator;

    // A shade of the highlight at alpha `al`, k steps of emphasis away from
    // it: brighter on a dark panel, darker on a light one, so a hovered or
    // pressed row always moves further from the background, never back into it.
    const bool    light = theme_is_light();
    const ImVec4& h = g_theme.highlight;
    auto hl = [&](float k, float al) -> ImVec4 {
        if (light) k = 1.0f / k;
        return { std::min(1.0f, h.x * k), std::min(1.0f, h.y * k),
                 std::min(1.0f, h.z * k), al };
    };

    ImVec4* c = s.Colors;

    // Backgrounds
    c[ImGuiCol_WindowBg]              = bg;
    c[ImGuiCol_ChildBg]               = { 0.0f, 0.0f, 0.0f, 0.0f };
    c[ImGuiCol_PopupBg]               = g_theme.bg_child_dark;

    // Borders
    c[ImGuiCol_Border]                = { sp.x, sp.y, sp.z, 0.70f };
    c[ImGuiCol_BorderShadow]          = { 0.0f, 0.0f, 0.0f, 0.0f  };

    // Text
    c[ImGuiCol_Text]                  = g_theme.col_text;
    c[ImGuiCol_TextDisabled]          = g_theme.col_no_link_muted;

    // Frames (input fields, combos)
    // Input fields: on a light panel, the wells' near-white, as paper forms do.
    c[ImGuiCol_FrameBg]               = light ? g_theme.bg_child_darker
                                              : ImVec4{ bg.x + 0.01f, bg.y, bg.z, 1.0f };
    c[ImGuiCol_FrameBgHovered]        = hl(0.86f, 0.50f);
    c[ImGuiCol_FrameBgActive]         = hl(1.29f, 0.70f);

    // Title bars
    c[ImGuiCol_TitleBg]               = light ? g_theme.bg_child_dark
                                              : ImVec4{ bg.x, bg.y * 0.7f, bg.z, 1.0f };
    c[ImGuiCol_TitleBgActive]         = hl(0.57f, 1.0f);
    c[ImGuiCol_TitleBgCollapsed]      = { bg.x, bg.y, bg.z, 0.75f };
    c[ImGuiCol_MenuBarBg]             = { bg.x, bg.y, bg.z, 1.0f };

    // Scrollbar
    c[ImGuiCol_ScrollbarBg]           = light ? ImVec4{ bg.x * 0.92f, bg.y * 0.92f, bg.z * 0.92f, 1.0f }
                                              : ImVec4{ bg.x * 0.5f, bg.y * 0.5f, bg.z * 0.5f, 1.0f };
    c[ImGuiCol_ScrollbarGrab]         = hl(1.00f, 1.0f);
    c[ImGuiCol_ScrollbarGrabHovered]  = hl(1.43f, 1.0f);
    c[ImGuiCol_ScrollbarGrabActive]   = hl(1.86f, 1.0f);

    // Check / Slider
    c[ImGuiCol_CheckMark]             = g_theme.accent;
    c[ImGuiCol_SliderGrab]            = hl(1.71f, 1.0f);
    c[ImGuiCol_SliderGrabActive]      = g_theme.accent;

    // Buttons — dark plate, amber wash on hover
    c[ImGuiCol_Button]                = g_theme.btn_intlk_off_base;
    c[ImGuiCol_ButtonHovered]         = g_theme.flash_normal_hov;
    c[ImGuiCol_ButtonActive]          = g_theme.flash_normal_press;

    // Headers (combo rows, selectables)
    c[ImGuiCol_Header]                = hl(1.00f, 0.50f);
    c[ImGuiCol_HeaderHovered]         = hl(1.49f, 0.60f);
    c[ImGuiCol_HeaderActive]          = hl(2.00f, 0.70f);

    // Separators
    c[ImGuiCol_Separator]             = { sp.x, sp.y, sp.z, 0.50f };
    c[ImGuiCol_SeparatorHovered]      = { sp.x * 1.30f, sp.y * 1.30f, sp.z * 1.30f, 0.70f };
    c[ImGuiCol_SeparatorActive]       = g_theme.accent;

    // Resize grip
    c[ImGuiCol_ResizeGrip]            = hl(1.57f, 0.25f);
    c[ImGuiCol_ResizeGripHovered]     = hl(2.00f, 0.60f);
    c[ImGuiCol_ResizeGripActive]      = g_theme.accent;

    // Tabs
    c[ImGuiCol_Tab]                   = { bg.x + 0.01f, bg.y, bg.z, 1.0f };
    c[ImGuiCol_TabHovered]            = hl(1.26f, 0.70f);
    c[ImGuiCol_TabActive]             = hl(0.80f, 1.0f);
    c[ImGuiCol_TabUnfocused]          = { bg.x, bg.y, bg.z, 1.0f };
    c[ImGuiCol_TabUnfocusedActive]    = hl(0.46f, 1.0f);

    // Tables
    c[ImGuiCol_TableHeaderBg]         = g_theme.bg_child_dark;
    c[ImGuiCol_TableBorderStrong]     = { sp.x * 0.89f, sp.y * 0.89f, sp.z * 0.89f, 0.80f };
    c[ImGuiCol_TableBorderLight]      = { sp.x * 0.57f, sp.y * 0.57f, sp.z * 0.57f, 0.50f };
    c[ImGuiCol_TableRowBg]            = { 0.0f, 0.0f, 0.0f, 0.0f };
    c[ImGuiCol_TableRowBgAlt]         = { a.x, a.y, a.z, 0.04f };

    // Nav
    c[ImGuiCol_NavHighlight]          = g_theme.accent;
    c[ImGuiCol_NavWindowingHighlight] = { a.x, a.y, a.z, 0.70f };
    c[ImGuiCol_NavWindowingDimBg]     = { 0.0f, 0.0f, 0.0f, 0.20f };
    c[ImGuiCol_ModalWindowDimBg]      = { 0.0f, 0.0f, 0.0f, 0.45f };

    // The dimming behind a modal goes under its glass rather than over it, so
    // glass_render() does that itself.
    c[ImGuiCol_PopupBg] = ui_popup_bg(g_theme.bg_child_dark);
    if (ui_glass()) c[ImGuiCol_ModalWindowDimBg].w = 0.0f;
}

// ── Section 7: Shared separator helper ───────────────────────────────────────

inline void themed_sep()
{
    ImGui::PushStyleColor(ImGuiCol_Separator, col_separator());
    ImGui::Separator();
    ImGui::PopStyleColor();
}

// ── Section 8: Artificial horizon color accessors ─────────────────────────────
// (values live in ThemeVars — use these instead of the old constexpr ImU32)

inline ImU32 ah_sky()            { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_sky); }
inline ImU32 ah_ground()         { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_ground); }
inline ImU32 ah_horizon_line()   { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_horizon_line); }
inline ImU32 ah_pitch_ladder()   { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_pitch_ladder); }
inline ImU32 ah_pitch_label_bg() { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_pitch_label_bg); }
inline ImU32 ah_pitch_label()    { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_pitch_label); }
inline ImU32 ah_crosshair()      { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_crosshair); }
inline ImU32 ah_overlay_bg()     { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_overlay_bg); }
inline ImU32 ah_airspeed_text()  { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_airspeed_text); }
inline ImU32 ah_throttle_text()  { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_throttle_text); }
inline ImU32 ah_heading_text()   { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_heading_text); }
inline ImU32 ah_roll_arc()       { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_roll_arc); }
inline ImU32 ah_roll_tick()      { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_roll_tick); }
inline ImU32 ah_roll_label()     { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_roll_label); }
inline ImU32 ah_roll_pointer()   { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_roll_pointer); }
inline ImU32 ah_border()         { return ImGui::ColorConvertFloat4ToU32(g_theme.ah_border); }

// ── Section 9: Map color accessors ───────────────────────────────────────────

inline ImU32 map_tile_placeholder() { return ImGui::ColorConvertFloat4ToU32(g_theme.map_tile_placeholder); }
inline ImU32 map_vehicle_fill()     { return ImGui::ColorConvertFloat4ToU32(g_theme.map_vehicle_fill); }
inline ImU32 map_vehicle_ring()     { return ImGui::ColorConvertFloat4ToU32(g_theme.map_vehicle_ring); }
inline ImU32 map_track()            { return ImGui::ColorConvertFloat4ToU32(g_theme.map_track); }
inline ImU32 map_attr_bg()          { return ImGui::ColorConvertFloat4ToU32(g_theme.map_attr_bg); }
inline ImU32 map_attr_text()        { return ImGui::ColorConvertFloat4ToU32(g_theme.map_attr_text); }

// ── Section 10: EKF color accessors ──────────────────────────────────────────

inline ImU32 ekf_bg()      { return ImGui::ColorConvertFloat4ToU32(g_theme.ekf_bg); }
inline ImU32 ekf_outline()  { return ImGui::ColorConvertFloat4ToU32(g_theme.ekf_outline); }
inline ImU32 ekf_label()    { return ImGui::ColorConvertFloat4ToU32(g_theme.ekf_label); }

// ── Section 11: Shared style dimensions ──────────────────────────────────────

static constexpr float FRAME_BORDER_NORMAL = 1.0f;
static constexpr float FRAME_BORDER_BOLD   = 1.5f;
static constexpr float PANEL_BORDER_THICKNESS = 1.5f;

// ── Section 12: Artificial horizon line thicknesses ──────────────────────────

static constexpr float AH_THICK_HORIZON    = 2.5f;
static constexpr float AH_THICK_CROSSHAIR  = 3.0f;
static constexpr float AH_THICK_PITCH_BOLD = 2.0f;
static constexpr float AH_THICK_PITCH_THIN = 1.4f;
static constexpr float AH_THICK_ROLL_ARC   = 2.0f;
static constexpr float AH_THICK_ROLL_TICK  = 1.8f;
static constexpr float AH_THICK_BORDER     = 2.0f;
