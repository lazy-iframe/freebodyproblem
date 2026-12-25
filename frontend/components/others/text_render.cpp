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

#include "frontend/components/others/text_render.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <new>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_LCD_FILTER_H
#include FT_SIZES_H

#include "frontend/source/app_log.hpp"
#include "frontend/source/gl3.hpp"
#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_internal.h"   // ImFontLoader

namespace {

// ── Glyphs ────────────────────────────────────────────────────────────────────

// Two loaders alike but for this: ImGui draws every glyph again when it is given
// a different one.
bool s_subpixel = true;     // what the glyphs in the atlas are
bool s_wanted   = true;     // what Settings asks for
bool s_shader   = false;    // text goes through the shader below

// At twice the pixels or more the stripes are too fine to matter, and colour
// fringes are all that would be left of them.
constexpr float SUBPIXEL_MAX_DENSITY = 2.0f;

struct Face {
    FT_Face      ft     = nullptr;
    ImFontBaked* active = nullptr;   // whose size the face is set to
};
struct Size { FT_Size ft = nullptr; };

bool loader_init(ImFontAtlas* atlas)
{
    FT_Library lib = nullptr;
    if (FT_Init_FreeType(&lib) != 0) return false;
    // Only a build with ClearType-style rendering has a filter to set. Others
    // shift the outline for each stripe instead, and need none.
    FT_Library_SetLcdFilter(lib, FT_LCD_FILTER_LIGHT);
    atlas->FontLoaderData = lib;
    return true;
}

void loader_shutdown(ImFontAtlas* atlas)
{
    FT_Done_FreeType((FT_Library)atlas->FontLoaderData);
    atlas->FontLoaderData = nullptr;
}

void src_destroy(ImFontAtlas*, ImFontConfig* src)
{
    auto* face = (Face*)src->FontLoaderData;
    if (!face) return;
    if (face->ft) FT_Done_Face(face->ft);
    IM_DELETE(face);
    src->FontLoaderData = nullptr;
}

bool src_init(ImFontAtlas* atlas, ImFontConfig* src)
{
    auto* face = IM_NEW(Face)();
    src->FontLoaderData = face;
    if (FT_New_Memory_Face((FT_Library)atlas->FontLoaderData, (const FT_Byte*)src->FontData,
                           (FT_Long)src->FontDataSize, (FT_Long)src->FontNo, &face->ft) == 0 &&
        FT_Select_Charmap(face->ft, FT_ENCODING_UNICODE) == 0)
        return true;
    src_destroy(atlas, src);
    return false;
}

bool src_contains(ImFontAtlas*, ImFontConfig* src, ImWchar c)
{
    return FT_Get_Char_Index(((Face*)src->FontLoaderData)->ft, c) != 0;
}

bool baked_init(ImFontAtlas*, ImFontConfig* src, ImFontBaked* baked, void* data)
{
    auto* face = (Face*)src->FontLoaderData;
    auto* size = IM_PLACEMENT_NEW(data) Size();
    if (FT_New_Size(face->ft, &size->ft) != 0) return false;
    FT_Activate_Size(size->ft);
    face->active = baked;

    // ImGui's sizes are from the top of the ascenders to the foot of the descenders.
    const float density = src->RasterizerDensity * baked->RasterizerDensity;
    FT_Size_RequestRec req = {};
    req.type   = FT_SIZE_REQUEST_TYPE_REAL_DIM;
    req.height = (FT_Long)(baked->Size * src->ExtraSizeScale * density * 64.0f);
    FT_Request_Size(face->ft, &req);

    if (!src->MergeMode) {
        const FT_Size_Metrics& m = size->ft->metrics;
        baked->Ascent  = std::ceil((float)m.ascender  / 64.0f) / density;
        baked->Descent = std::ceil((float)m.descender / 64.0f) / density;
    }
    return true;
}

void baked_destroy(ImFontAtlas*, ImFontConfig* src, ImFontBaked* baked, void* data)
{
    auto* face = (Face*)src->FontLoaderData;
    if (face && face->active == baked) face->active = nullptr;
    auto* size = (Size*)data;
    if (size->ft) FT_Done_Size(size->ft);
    size->ft = nullptr;
}

bool load_glyph(ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked* baked, void* data,
                ImWchar c, ImFontGlyph* out, float* out_advance)
{
    auto* face = (Face*)src->FontLoaderData;
    const FT_UInt index = FT_Get_Char_Index(face->ft, c);
    if (index == 0) return false;
    if (face->active != baked) {
        FT_Activate_Size(((Size*)data)->ft);
        face->active = baked;
    }
    if (FT_Load_Glyph(face->ft, index, FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_LIGHT) != 0) return false;

    const FT_GlyphSlot slot    = face->ft->glyph;
    const float        density = src->RasterizerDensity * baked->RasterizerDensity;
    const float        advance = std::round((float)slot->linearHoriAdvance / 65536.0f) / density;
    if (out_advance) { *out_advance = advance; return true; }

    const bool lcd = s_shader && s_subpixel && density < SUBPIXEL_MAX_DENSITY;
    if (FT_Render_Glyph(slot, lcd ? FT_RENDER_MODE_LCD : FT_RENDER_MODE_NORMAL) != 0) return false;
    const FT_Bitmap& bmp = slot->bitmap;
    const int w = (int)bmp.width / (lcd ? 3 : 1), h = (int)bmp.rows;

    out->Codepoint = c;
    out->AdvanceX  = advance;
    if (w == 0 || h == 0) return true;

    const ImFontAtlasRectId id = ImFontAtlasPackAddRect(atlas, w, h);
    if (id == ImFontAtlasRectId_Invalid) return false;

    // For the shader the coverage is in the colour, under a solid alpha. ImGui's own
    // shapes in the atlas are the other way about, white under their coverage, so
    // colour times alpha is the coverage of either.
    atlas->Builder->TempBuffer.resize(w * h * 4);
    unsigned char* px = (unsigned char*)atlas->Builder->TempBuffer.Data;
    for (int y = 0; y < h; ++y) {
        const unsigned char* row = bmp.buffer + (std::ptrdiff_t)y * bmp.pitch;
        for (int x = 0; x < w; ++x, px += 4) {
            const unsigned char* at = row + (lcd ? x * 3 : x);
            px[0] = s_shader ? at[0]              : 255;
            px[1] = s_shader ? at[lcd ? 1 : 0]    : 255;
            px[2] = s_shader ? at[lcd ? 2 : 0]    : 255;
            px[3] = s_shader ? 255                : at[0];
        }
    }

    const float ref   = baked->OwnerFont->Sources[0]->SizePixels;
    const float scale = ref != 0.0f ? baked->Size / ref : 1.0f;
    const float off_x = std::floor(src->GlyphOffset.x * scale + 0.5f);
    const float off_y = std::floor(src->GlyphOffset.y * scale + 0.5f) + baked->Ascent;
    out->X0 = (float)slot->bitmap_left / density + off_x;
    out->Y0 = (float)-slot->bitmap_top / density + off_y;
    out->X1 = out->X0 + (float)w / density;
    out->Y1 = out->Y0 + (float)h / density;
    out->Visible = true;
    out->PackId  = id;
    ImFontAtlasBakedSetFontGlyphBitmap(atlas, baked, src, out, ImFontAtlasPackGetRect(atlas, id),
                                       (const unsigned char*)atlas->Builder->TempBuffer.Data,
                                       ImTextureFormat_RGBA32, w * 4);
    return true;
}

const ImFontLoader* loader(bool subpixel)
{
    static ImFontLoader both[2];
    ImFontLoader& l = both[subpixel ? 1 : 0];
    l.Name                 = subpixel ? "FreeType, subpixel" : "FreeType, greyscale";
    l.LoaderInit           = loader_init;
    l.LoaderShutdown       = loader_shutdown;
    l.FontSrcInit          = src_init;
    l.FontSrcDestroy       = src_destroy;
    l.FontSrcContainsGlyph = src_contains;
    l.FontBakedInit        = baked_init;
    l.FontBakedDestroy     = baked_destroy;
    l.FontBakedLoadGlyph   = load_glyph;
    l.FontBakedSrcLoaderDataSize = sizeof(Size);
    return &l;
}

// ── Shader ────────────────────────────────────────────────────────────────────

constexpr GLenum SRC1_COLOR = 0x88F9, ONE_MINUS_SRC1_COLOR = 0x88FA, ONE_MINUS_SRC1_ALPHA = 0x88FB;

// Text is placed on whole units of the layout, which at a scale such as 125% are not
// whole pixels, and would be blurred by the texture filter. Its corners are moved to
// the nearest pixel there. Shapes are not: they are the vertices whose texture
// coordinate is the atlas's white pixel or in its strip of line textures.
const char* const VS = R"(#version 330 core
in vec2 Position;
in vec2 UV;
in vec4 Color;
uniform mat4 u_proj;
uniform vec2 u_snap;      // framebuffer pixels per unit; 0 to leave corners alone
uniform vec2 u_white;
uniform vec4 u_lines;
out vec2 v_uv;
out vec4 v_color;
void main()
{
    v_uv = UV;
    v_color = Color;
    vec2 p = Position;
    bool shape = all(lessThan(abs(UV - u_white), vec2(1e-5))) ||
                 (all(greaterThanEqual(UV, u_lines.xy)) && all(lessThanEqual(UV, u_lines.zw)));
    // Just over a half, so that corners an exact half off all go the same way.
    if (u_snap.x > 0.0 && !shape) p = floor(p * u_snap + 0.51) / u_snap;
    gl_Position = u_proj * vec4(p, 0.0, 1.0);
}
)";

// Blending is on gamma-encoded colours, which leaves light text on a dark ground
// thinner than it should be; its partly covered pixels are raised to make up for it.
const char* const FS = R"(#version 330 core
in vec2 v_uv;
in vec4 v_color;
uniform sampler2D u_tex;
layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_cover;
void main()
{
    vec4  t    = texture(u_tex, v_uv);
    float luma = dot(v_color.rgb, vec3(0.299, 0.587, 0.114));
    vec3  c    = pow(t.rgb, vec3(mix(1.0, 0.75, luma))) * t.a * v_color.a;
    float a    = max(c.r, max(c.g, c.b));
    o_color = vec4(v_color.rgb, a);
    o_cover = vec4(c, a);
}
)";

struct {
    GLuint id = 0;
    GLint  proj = -1, snap = -1, white = -1, lines = -1, tex = -1;
} s_prog;
GLuint            s_imgui_prog = 0;     // as last seen; its attribute locations are ours too
const ImDrawData* s_drawing    = nullptr;

GLuint compile(GLenum type, const char* src)
{
    const GLuint sh = gl3::CreateShader(type);
    gl3::ShaderSource(sh, 1, &src, nullptr);
    gl3::CompileShader(sh);
    GLint ok = 0;
    gl3::GetShaderiv(sh, gl3::COMPILE_STATUS, &ok);
    if (ok) return sh;
    char log[512] = {};
    gl3::GetShaderInfoLog(sh, sizeof(log), nullptr, log);
    gcs_log("text: shader failed: %s", log);
    gl3::DeleteShader(sh);
    return 0;
}

// The vertex layout is set up by ImGui's renderer, for its own program.
bool link(GLuint imgui_prog)
{
    if (imgui_prog)
        for (const char* name : { "Position", "UV", "Color" })
            gl3::BindAttribLocation(s_prog.id, (GLuint)gl3::GetAttribLocation(imgui_prog, name), name);
    gl3::LinkProgram(s_prog.id);
    GLint ok = 0;
    gl3::GetProgramiv(s_prog.id, gl3::LINK_STATUS, &ok);
    const auto u = [](const char* n) { return gl3::GetUniformLocation(s_prog.id, n); };
    s_prog.proj  = u("u_proj");  s_prog.snap  = u("u_snap"); s_prog.white = u("u_white");
    s_prog.lines = u("u_lines"); s_prog.tex   = u("u_tex");
    return ok != 0;
}

bool build_program()
{
    if (!gl3::load()) return false;
    const GLuint vs = compile(gl3::VERTEX_SHADER, VS);
    const GLuint fs = compile(gl3::FRAGMENT_SHADER, FS);
    if (vs && fs) {
        s_prog.id = gl3::CreateProgram();
        gl3::AttachShader(s_prog.id, vs);
        gl3::AttachShader(s_prog.id, fs);
    }
    if (vs) gl3::DeleteShader(vs);
    if (fs) gl3::DeleteShader(fs);
    return s_prog.id && link(0);
}

void begin_text(const ImDrawList*, const ImDrawCmd*)
{
    GLint now = 0;
    glGetIntegerv(gl3::CURRENT_PROGRAM, &now);
    if ((GLuint)now != s_imgui_prog) {
        s_imgui_prog = (GLuint)now;
        link(s_imgui_prog);
    }
    const ImDrawData& d = *s_drawing;
    const float l = d.DisplayPos.x, t = d.DisplayPos.y, w = d.DisplaySize.x, h = d.DisplaySize.y;
    const float proj[16] = { 2.0f / w, 0, 0, 0,   0, -2.0f / h, 0, 0,   0, 0, -1, 0,
                             -(2.0f * l + w) / w, (2.0f * t + h) / h, 0, 1 };
    const ImVec2 k     = d.FramebufferScale;
    const bool   whole = k.x == std::floor(k.x) && k.y == std::floor(k.y);

    const ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
    ImVec4 lines{ 1e9f, 1e9f, -1e9f, -1e9f };
    for (const ImVec4& uv : atlas.TexUvLines) {
        lines.x = std::min({ lines.x, uv.x, uv.z });  lines.y = std::min({ lines.y, uv.y, uv.w });
        lines.z = std::max({ lines.z, uv.x, uv.z });  lines.w = std::max({ lines.w, uv.y, uv.w });
    }

    gl3::UseProgram(s_prog.id);
    gl3::Uniform1i(s_prog.tex, 0);
    gl3::UniformMatrix4fv(s_prog.proj, 1, GL_FALSE, proj);
    gl3::Uniform2f(s_prog.snap, whole ? 0.0f : k.x, whole ? 0.0f : k.y);
    gl3::Uniform2f(s_prog.white, atlas.TexUvWhitePixel.x, atlas.TexUvWhitePixel.y);
    gl3::Uniform4f(s_prog.lines, lines.x, lines.y, lines.z, lines.w);
    gl3::BlendFuncSeparate(SRC1_COLOR, ONE_MINUS_SRC1_COLOR, GL_ONE, ONE_MINUS_SRC1_ALPHA);
}

void end_text(const ImDrawList*, const ImDrawCmd*)
{
    gl3::UseProgram(s_imgui_prog);
    gl3::BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

// Puts a callback wherever the list goes from the atlas to an image or back. `on` is
// carried from one list to the next, as the GL state is.
void add_switches(ImDrawList& list, bool& on)
{
    static ImVector<ImDrawCmd> out;
    out.resize(0);
    for (const ImDrawCmd& cmd : list.CmdBuffer) {
        if (cmd.UserCallback == ImDrawCallback_ResetRenderState) {
            on = false;
        } else if (!cmd.UserCallback && cmd.ElemCount) {
            const bool atlas = cmd.TexRef._TexData != nullptr;   // images have only an id
            if (atlas != on) {
                ImDrawCmd sw;
                sw.UserCallback = atlas ? begin_text : end_text;
                out.push_back(sw);
                on = atlas;
            }
        }
        out.push_back(cmd);
    }
    if (out.Size != list.CmdBuffer.Size) list.CmdBuffer = out;
}

} // namespace

// ── Interface ─────────────────────────────────────────────────────────────────

void text_render_init(ImFontAtlas* atlas, bool subpixel)
{
    s_shader = build_program();
    if (!s_shader) gcs_log("text: no subpixel smoothing on this driver, using greyscale");
    s_subpixel = s_wanted = subpixel;
    atlas->SetFontLoader(loader(s_subpixel));
}

void text_render_shutdown()
{
    if (s_prog.id) gl3::DeleteProgram(s_prog.id);
    s_prog.id = 0;
    s_shader  = false;
}

void text_render_set_subpixel(bool on)   { s_wanted = on; }
bool text_render_subpixel_available()    { return s_shader; }

void text_render_begin_frame()
{
    if (s_wanted == s_subpixel) return;
    s_subpixel = s_wanted;
    ImGui::GetIO().Fonts->SetFontLoader(loader(s_subpixel));
}

void text_render_draw(ImDrawData* draw_data)
{
    if (s_shader) {
        s_drawing = draw_data;
        bool on = false;
        for (ImDrawList* list : draw_data->CmdLists) add_switches(*list, on);
    }
    ImGui_ImplOpenGL3_RenderDrawData(draw_data);
    s_drawing = nullptr;
}
