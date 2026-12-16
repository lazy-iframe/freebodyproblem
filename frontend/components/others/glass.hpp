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

// ─────────────────────────────────────────────────────────────────────────────
// glass — the frosted panes of the Glass look
//
// ImGui blends a translucent window straight over what is under it, which
// leaves the text behind a dialog legible through it and fighting its own. A
// pane of glass shows the colour of what is behind and none of its detail, so
// that has to be blurred — and ImGui's renderer has nothing to blur with.
//
// So the frame is drawn in pieces. ImGui hands over one draw list per window,
// back to front; everything up to a glass window is drawn, the screen behind
// the window is copied and blurred, the pane is painted from that, and drawing
// carries on with the window itself, whose own background is left clear. A pane
// over a pane therefore blurs it like anything else.
//
// Every popup, dialog and tooltip is glass without being asked. Anything else
// floating over the picture says so with glass_mark_window(). With no glass on
// screen, or in the Solid look, a frame costs exactly what it did before.
// ─────────────────────────────────────────────────────────────────────────────

// Builds the shaders on first call; false when this driver cannot, and popups
// should then be given a solid background. GL thread, context current.
bool glass_init();
void glass_shutdown();

// Forget last frame's marks. Before any window is drawn.
void glass_begin_frame();

// Make the window being drawn (between Begin and End) a pane of glass. `tint`
// is how much of the pane is the panel colour rather than what is behind it, beside
// a dialog's 0.55; the user's transparency setting scales them all together.
// Its ImGui background should be clear. Does nothing while glass is off.
void glass_mark_window(float tint);

// A pane of a dialog's tint under everything in `list`, for what is drawn
// straight onto a draw list and has no window: the splash screen. Logical
// pixels. `dim` darkens the whole screen behind it, and `alpha` fades the pane.
// For this frame only, and nothing while glass is off.
void glass_mark_list(const ImDrawList* list, ImVec2 pos, ImVec2 size,
                     float round, float dim, float alpha);

// Draws the frame: ImGui_ImplOpenGL3_RenderDrawData(), with the panes put in.
void glass_render(ImDrawData* draw_data, int fb_w, int fb_h);
