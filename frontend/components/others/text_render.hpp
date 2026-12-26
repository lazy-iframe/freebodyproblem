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

// How text is turned into pixels.
//
// Glyphs are drawn by FreeType with light hinting: horizontal strokes sit on
// whole rows of pixels, and advances are whole pixels, so every letter lands on
// the grid it was drawn for. ImGui's own rasterizer does neither.
//
// With subpixel smoothing a glyph also has a coverage of its own for the red,
// green and blue stripe of each pixel, as ClearType does. Blending those needs a
// shader ImGui's renderer does not have. It is put in through draw callbacks, only
// round what is drawn from the font atlas.

#pragma once

struct ImDrawData;
struct ImFontAtlas;

// Before any font is drawn, with the GL context current. A driver without what the
// shader needs gets greyscale text through ImGui's own.
void text_render_init(ImFontAtlas* atlas, bool subpixel);
void text_render_shutdown();

// For Settings. In force from the next frame, when glyphs are drawn again.
void text_render_set_subpixel(bool on);
bool text_render_subpixel_available();

// Between frames: before ImGui::NewFrame().
void text_render_begin_frame();

// In place of ImGui_ImplOpenGL3_RenderDrawData().
void text_render_draw(ImDrawData* draw_data);
