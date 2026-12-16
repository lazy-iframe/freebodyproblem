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

#include "frontend/components/others/glass.hpp"
#include "frontend/source/app_log.hpp"
#include "frontend/source/gl3.hpp"
#include "frontend/source/theme.hpp"
#include "imgui_impl_opengl3.h"
#include "imgui_internal.h"   // the windows, to tell whose draw list is whose
#include <algorithm>
#include <cmath>
#include <vector>

namespace {

// ── Shaders ───────────────────────────────────────────────────────────────────

// One triangle over the whole viewport; the scissor does the cutting.
const char* VS = R"(#version 330 core
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Down to a quarter size: four bilinear taps cover the sixteen pixels.
const char* FS_DOWN = R"(#version 330 core
uniform sampler2D u_src;
uniform vec2 u_texel;       // one source pixel
uniform vec2 u_scale;       // destination pixel to source uv
out vec4 o_color;
void main() {
    vec2 uv = gl_FragCoord.xy * u_scale;
    vec3 c = texture(u_src, uv + u_texel * vec2(-1.0, -1.0)).rgb
           + texture(u_src, uv + u_texel * vec2( 1.0, -1.0)).rgb
           + texture(u_src, uv + u_texel * vec2(-1.0,  1.0)).rgb
           + texture(u_src, uv + u_texel * vec2( 1.0,  1.0)).rgb;
    o_color = vec4(c * 0.25, 1.0);
}
)";

// A nine-tap gaussian along u_step, in five fetches. Only of what is under the
// pane: past its edges, u_box, the picture is mirrored, or a bright button beside
// a dialog would glow in it.
const char* FS_BLUR = R"(#version 330 core
uniform sampler2D u_src;
uniform vec2 u_step;
uniform vec2 u_scale;
uniform vec4 u_box;         // the pane, low and high corner, in uv
out vec4 o_color;
vec3 under(vec2 uv) {
    uv = u_box.xy + abs(uv - u_box.xy);
    uv = u_box.zw - abs(u_box.zw - uv);
    return texture(u_src, clamp(uv, u_box.xy, u_box.zw)).rgb;
}
void main() {
    vec2 uv = gl_FragCoord.xy * u_scale;
    vec3 c = under(uv) * 0.2270270;
    c += (under(uv + u_step * 1.3846154) + under(uv - u_step * 1.3846154)) * 0.3162162;
    c += (under(uv + u_step * 3.2307692) + under(uv - u_step * 3.2307692)) * 0.0702703;
    o_color = vec4(c, 1.0);
}
)";

// The pane: what is behind it, tinted, in a rounded rectangle with a soft
// shadow under it. What shows through is first held to the tint's side of
// mid-grey, so snow or a white building under a dark dialog cannot wash out
// its text, nor night imagery muddy a light one.
//
// With u_edge the glass is thick, and in two layers. Underneath is the screen as
// it is, sharp, warped by the curve of the edge: each point shows what lies
// further in, red a little less and blue a little more, so nothing is seen that is
// not under the glass. The warp has no beginning — it grows exponentially toward
// the rim, and never so fast that the picture folds back on itself. Over it lies the frosting,
// the blur and most of the tint: whole in the middle, feathered away just short
// of the rim. The one fades as the other bends harder, so no line shows where
// the edge starts. Nothing is lit: every side of the rim looks the same.
const char* FS_PANE = R"(#version 330 core
uniform sampler2D u_src;
uniform vec2  u_scale;
uniform vec4  u_rect;       // centre, half size; pixels, y up
uniform float u_round;
uniform float u_shadow;     // reach in pixels
uniform vec4  u_tint;
uniform float u_light;      // 1 on a light theme
uniform float u_alpha;      // the whole pane's, shadow and all
uniform sampler2D u_sharp;  // the screen unblurred
uniform vec2  u_sharp_scale;
uniform float u_edge;       // strength of the edge, 0..1; 0 is flat glass
uniform float u_bend;       // how far the rim bends what it shows, in pixels
uniform float u_fall;       // what the bend falls away over; more than u_bend * 1.05
uniform float u_feather;    // what the frosting fades out over, in pixels
out vec4 o_color;
float box(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}
// Away from the middle, square to the nearest edge; round the corner in an arc.
vec2 outward(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    vec2 n = (q.x > 0.0 && q.y > 0.0) ? normalize(q)
           : (q.x > q.y) ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    return n * vec2(p.x < 0.0 ? -1.0 : 1.0, p.y < 0.0 ? -1.0 : 1.0);
}
vec3 sharp(vec2 at) { return texture(u_sharp, at * u_sharp_scale).rgb; }
void main() {
    vec2  p     = gl_FragCoord.xy - u_rect.xy;
    float d     = box(p, u_rect.zw, u_round);
    float cover = clamp(0.5 - d, 0.0, 1.0);

    float ds    = box(p + vec2(0.0, u_shadow * 0.25), u_rect.zw, u_round + 2.0);
    float s     = 1.0 - smoothstep(-u_shadow * 0.3, u_shadow, ds);
    s = s * s * mix(0.50, 0.28, u_light);

    vec3  b     = texture(u_src, gl_FragCoord.xy * u_scale).rgb;
    float frost = 1.0;          // of the frosting
    if (u_edge > 0.0 && d > -u_feather * 4.0 && d < 1.0) {
        // In the rounded look the edge turns the corner in a wide arc, or the
        // warp would crease there.
        float r     = u_round > 0.0 ? max(u_round, u_feather * 2.0) : 0.0;
        float depth = max(-box(p, u_rect.zw, r), 0.0);
        // Nine tenths there at u_feather, with a long tail after it: a ramp
        // that stopped anywhere would show where.
        float x = max(depth - 1.0, 0.0) / u_feather;
        frost = 1.0 - exp(-2.3 * x * x);
        if (frost < 0.996) {
            vec2 at   = gl_FragCoord.xy;
            vec2 bend = -outward(p, u_rect.zw, r) * (u_bend * exp(-depth / u_fall));
            b = mix(vec3(sharp(at + bend * 0.95).r, sharp(at + bend).g,
                         sharp(at + bend * 1.05).b), b, frost);
        }
    }
    const vec3 LUM = vec3(0.2126, 0.7152, 0.0722);
    float l = dot(b, LUM);
    b = max(mix(vec3(l), b, 1.35), 0.0);                // blurring greys it
    if (u_light > 0.5) b = mix(b, vec3(1.0), max(0.0, 0.62 - l));
    else               b *= min(1.0, 0.42 / max(l, 1e-3));

    vec3  c  = mix(b, u_tint.rgb, u_tint.a * mix(0.55, 1.0, frost));
    float a = cover + s * (1.0 - cover);
    o_color = vec4(c * cover / max(a, 1e-4), a * u_alpha);
}
)";

// Plain darkness over everything behind a modal dialog.
const char* FS_DIM = R"(#version 330 core
uniform float u_dim;
out vec4 o_color;
void main() { o_color = vec4(0.0, 0.0, 0.0, u_dim); }
)";

// ── State ─────────────────────────────────────────────────────────────────────

constexpr int   DOWN      = 4;       // the blur runs at a quarter size
constexpr float POPUP_TINT = 0.55f;   // a dialog's; the other panes' are set to go with it
constexpr float MODAL_DIM = 0.45f;    // the screen behind a modal dialog
constexpr float FEATHER   = 11.0f;    // what the frosting fades out over at the edge, at
                                      // full strength; logical pixels
constexpr float BEND_FALL = 20.0f;    // what the rim's bend falls away over
constexpr float BLUR_UNIT = 0.5f;     // the strength at which blur_now()'s taps are a texel apart
constexpr float SHADOW    = 26.0f;   // logical pixels

// The blur for the strength set: `passes` of the gaussian, the i-th with its
// taps i * `step` texels apart. Full strength is twice as wide as BLUR_UNIT.
// Past BLUR_UNIT it takes more passes rather than only wider ones, whose taps
// would be far enough apart to see.
struct Blur {
    int   passes;      // 0: none at all, the pane is clear
    float step;
};

Blur blur_now()
{
    const float k = g_ui_blur / BLUR_UNIT;
    if (k < 0.01f) return { 0, 0.0f };
    const int passes = k <= 1.0f ? 3 : 5;
    int squares = 0;
    for (int i = 1; i <= passes; ++i) squares += i * i;
    // Widths add as squares: the same blur at k = 1 whichever way it is made up.
    const float step = k * std::sqrt(14.0f / (float)squares);
    return { passes, step };
}

// A pane's tint at the transparency set, which is a dialog's: the others keep
// their proportion to it.
float tint_now(float tint)
{
    return std::clamp(1.0f - (1.0f - tint) * g_ui_clear / (1.0f - POPUP_TINT), 0.0f, 1.0f);
}

struct Program {
    GLuint id = 0;
    GLint  texel = -1, scale = -1, step = -1, rect = -1, round = -1, shadow = -1,
           tint = -1, light = -1, dim = -1, alpha = -1,
           sharp = -1, sharp_scale = -1, edge = -1, bend = -1, feather = -1, fall = -1, box = -1;
};

int     s_state = 0;                 // 0 untried, 1 ready, -1 cannot
Program s_down, s_blur, s_pane, s_dim;
GLuint  s_vao = 0;
GLuint  s_screen = 0;                // a copy of the screen, full size
GLuint  s_small[2] = {}, s_fbo[2] = {};
int     s_w = 0, s_h = 0, s_sw = 0, s_sh = 0;

struct Mark { ImGuiID window; float tint; };
std::vector<Mark> s_marks;

struct ListMark { const ImDrawList* list; ImVec2 pos, size; float round, dim, alpha; };
std::vector<ListMark> s_list_marks;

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
    gcs_log("glass: shader failed: %s", log);
    gl3::DeleteShader(sh);
    return 0;
}

bool build(Program& p, const char* fs_src)
{
    const GLuint vs = compile(gl3::VERTEX_SHADER, VS);
    const GLuint fs = compile(gl3::FRAGMENT_SHADER, fs_src);
    if (vs && fs) {
        p.id = gl3::CreateProgram();
        gl3::AttachShader(p.id, vs);
        gl3::AttachShader(p.id, fs);
        gl3::LinkProgram(p.id);
    }
    if (vs) gl3::DeleteShader(vs);
    if (fs) gl3::DeleteShader(fs);
    if (!p.id) return false;
    GLint ok = 0;
    gl3::GetProgramiv(p.id, gl3::LINK_STATUS, &ok);
    if (!ok) return false;

    const auto u = [&](const char* n) { return gl3::GetUniformLocation(p.id, n); };
    p.texel  = u("u_texel");  p.scale = u("u_scale"); p.step  = u("u_step");
    p.rect   = u("u_rect");   p.round = u("u_round"); p.shadow = u("u_shadow");
    p.tint   = u("u_tint");   p.light = u("u_light"); p.dim   = u("u_dim");
    p.alpha  = u("u_alpha");  p.sharp = u("u_sharp"); p.sharp_scale = u("u_sharp_scale");
    p.edge   = u("u_edge");   p.bend = u("u_bend"); p.feather = u("u_feather");
    p.fall   = u("u_fall");   p.box = u("u_box");
    return true;
}

void make_texture(GLuint& tex, int w, int h)
{
    if (!tex) glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, gl3::CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, gl3::CLAMP_TO_EDGE);
}

// Textures to match the screen. False if the driver will not render to them.
bool resize(int w, int h)
{
    if (w == s_w && h == s_h) return true;
    const int sw = (w + DOWN - 1) / DOWN, sh = (h + DOWN - 1) / DOWN;
    make_texture(s_screen, w, h);
    bool ok = true;
    for (int i = 0; i < 2; ++i) {
        make_texture(s_small[i], sw, sh);
        if (!s_fbo[i]) gl3::GenFramebuffers(1, &s_fbo[i]);
        gl3::BindFramebuffer(gl3::FRAMEBUFFER, s_fbo[i]);
        gl3::FramebufferTexture2D(gl3::FRAMEBUFFER, gl3::COLOR_ATTACHMENT0,
                                  GL_TEXTURE_2D, s_small[i], 0);
        ok = ok && gl3::CheckFramebufferStatus(gl3::FRAMEBUFFER) == gl3::FRAMEBUFFER_COMPLETE;
    }
    s_w = w; s_h = h; s_sw = sw; s_sh = sh;
    return ok;
}

// ── A pane ────────────────────────────────────────────────────────────────────

struct Pane {
    const ImDrawList* list;
    ImVec2 pos, size;      // framebuffer pixels, y down
    float  round, scale;
    float  tint;
    float  dim;            // a modal's: darken the screen first
    float  alpha;
};

void triangle() { glDrawArrays(GL_TRIANGLES, 0, 3); }

// The scissor for x0..x1, y0..y1 (y up), held to a w×h target.
bool scissor(int x0, int y0, int x1, int y1, int w, int h)
{
    x0 = std::clamp(x0, 0, w); x1 = std::clamp(x1, 0, w);
    y0 = std::clamp(y0, 0, h); y1 = std::clamp(y1, 0, h);
    if (x1 <= x0 || y1 <= y0) return false;
    glScissor(x0, y0, x1 - x0, y1 - y0);
    return true;
}

void draw_pane(const Pane& p, GLuint target)
{
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glEnable(GL_SCISSOR_TEST);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gl3::BindVertexArray(s_vao);
    gl3::ActiveTexture(gl3::TEXTURE0);

    // The screen's alpha stays as it is: a desktop that blends windows by it
    // would otherwise show through the panes.
    if (p.dim > 0.0f) {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
        glEnable(GL_BLEND);
        glScissor(0, 0, s_w, s_h);
        gl3::UseProgram(s_dim.id);
        gl3::Uniform1f(s_dim.dim, p.dim);
        triangle();
        glDisable(GL_BLEND);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }

    const int x0 = (int)std::floor(p.pos.x), x1 = (int)std::ceil(p.pos.x + p.size.x);
    const int y1 = s_h - (int)std::floor(p.pos.y);
    const int y0 = s_h - (int)std::ceil(p.pos.y + p.size.y);

    const Blur blur = blur_now();

    // What is behind it, and enough over for whole pixels of the small copy.
    constexpr int reach = DOWN * 2;
    const int cx0 = std::clamp(x0 - reach, 0, s_w), cx1 = std::clamp(x1 + reach, 0, s_w);
    const int cy0 = std::clamp(y0 - reach, 0, s_h), cy1 = std::clamp(y1 + reach, 0, s_h);
    if (cx1 <= cx0 || cy1 <= cy0) return;
    glBindTexture(GL_TEXTURE_2D, s_screen);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, cx0, cy0, cx0, cy0, cx1 - cx0, cy1 - cy0);

    if (blur.passes) {
        const float sx = 1.0f / (float)s_sw, sy = 1.0f / (float)s_sh;
        glViewport(0, 0, s_sw, s_sh);
        scissor(cx0 / DOWN, cy0 / DOWN, cx1 / DOWN + 1, cy1 / DOWN + 1, s_sw, s_sh);

        gl3::UseProgram(s_down.id);
        gl3::Uniform2f(s_down.texel, 1.0f / (float)s_w, 1.0f / (float)s_h);
        gl3::Uniform2f(s_down.scale, (float)DOWN / (float)s_w, (float)DOWN / (float)s_h);
        gl3::BindFramebuffer(gl3::FRAMEBUFFER, s_fbo[0]);
        triangle();

        gl3::UseProgram(s_blur.id);
        gl3::Uniform2f(s_blur.scale, sx, sy);
        // From the middle of the first small pixel wholly under the pane to that
        // of the last, as a sample between two pixels is of both.
        const auto low  = [](int a, int n) { return (float)((std::clamp(a, 0, n) + DOWN - 1) / DOWN) + 0.5f; };
        const auto high = [](int b, int n) { return (float)(std::clamp(b, 0, n) / DOWN) - 0.5f; };
        const float bx0 = low(x0, s_w), bx1 = std::max(bx0, high(x1, s_w));
        const float by0 = low(y0, s_h), by1 = std::max(by0, high(y1, s_h));
        gl3::Uniform4f(s_blur.box, bx0 * sx, by0 * sy, bx1 * sx, by1 * sy);
        for (int i = 1; i <= blur.passes; ++i) {
            gl3::BindFramebuffer(gl3::FRAMEBUFFER, s_fbo[1]);
            glBindTexture(GL_TEXTURE_2D, s_small[0]);
            gl3::Uniform2f(s_blur.step, sx * blur.step * (float)i, 0.0f);
            triangle();
            gl3::BindFramebuffer(gl3::FRAMEBUFFER, s_fbo[0]);
            glBindTexture(GL_TEXTURE_2D, s_small[1]);
            gl3::Uniform2f(s_blur.step, 0.0f, sy * blur.step * (float)i);
            triangle();
        }
    }

    gl3::BindFramebuffer(gl3::FRAMEBUFFER, target);
    glViewport(0, 0, s_w, s_h);
    const float shadow = SHADOW * p.scale;
    const int   m      = (int)(shadow * 1.3f) + 2;
    if (!scissor(x0 - m, y0 - m, x1 + m, y1 + m, s_w, s_h)) return;
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    glEnable(GL_BLEND);
    glBindTexture(GL_TEXTURE_2D, blur.passes ? s_small[0] : s_screen);
    const ImVec4& t = g_theme.bg_panel;
    gl3::UseProgram(s_pane.id);
    if (blur.passes)
        gl3::Uniform2f(s_pane.scale, 1.0f / (float)(s_sw * DOWN), 1.0f / (float)(s_sh * DOWN));
    else
        gl3::Uniform2f(s_pane.scale, 1.0f / (float)s_w, 1.0f / (float)s_h);
    gl3::Uniform4f(s_pane.rect, p.pos.x + p.size.x * 0.5f,
                   (float)s_h - (p.pos.y + p.size.y * 0.5f), p.size.x * 0.5f, p.size.y * 0.5f);
    gl3::Uniform1f(s_pane.round, p.round);
    gl3::Uniform1f(s_pane.shadow, shadow);
    gl3::Uniform4f(s_pane.tint, t.x, t.y, t.z, p.tint);
    gl3::Uniform1f(s_pane.light, theme_is_light() ? 1.0f : 0.0f);
    gl3::Uniform1f(s_pane.alpha, p.alpha);
    gl3::Uniform1f(s_pane.edge, g_ui_edge);
    // Both narrower on a small pane: a tooltip's text is close to its edge.
    const float small = std::min(p.size.x, p.size.y);
    const float fall  = std::max(1.0f, std::min(BEND_FALL * p.scale, small * 0.25f));
    gl3::Uniform1f(s_pane.fall, fall);
    gl3::Uniform1f(s_pane.bend, fall * 0.70f * std::sqrt(g_ui_edge));
    gl3::Uniform1f(s_pane.feather,
                   std::max(1.0f, std::min(FEATHER * std::sqrt(g_ui_edge) * p.scale, small * 0.16f)));
    gl3::Uniform1i(s_pane.sharp, 1);
    gl3::Uniform2f(s_pane.sharp_scale, 1.0f / (float)s_w, 1.0f / (float)s_h);
    gl3::ActiveTexture(gl3::TEXTURE0 + 1);
    glBindTexture(GL_TEXTURE_2D, s_screen);
    triangle();
    glBindTexture(GL_TEXTURE_2D, 0);
    gl3::ActiveTexture(gl3::TEXTURE0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

} // namespace

// ── Interface ─────────────────────────────────────────────────────────────────

bool glass_init()
{
    if (s_state) return s_state > 0;
    bool ok = gl3::load();
    ok = ok && build(s_down, FS_DOWN) && build(s_blur, FS_BLUR) &&
         build(s_pane, FS_PANE) && build(s_dim, FS_DIM);
    if (ok) gl3::GenVertexArrays(1, &s_vao);
    s_state = ok ? 1 : -1;
    if (!ok) gcs_log("glass: not available on this driver, dialogs are solid");
    return ok;
}

void glass_shutdown()
{
    if (s_state <= 0) return;
    for (Program* p : { &s_down, &s_blur, &s_pane, &s_dim }) gl3::DeleteProgram(p->id);
    gl3::DeleteVertexArrays(1, &s_vao);
    if (s_screen) {
        gl3::DeleteFramebuffers(2, s_fbo);
        glDeleteTextures(2, s_small);
        glDeleteTextures(1, &s_screen);
    }
    s_state = -1;
}

void glass_begin_frame()
{
    s_marks.clear();
    s_list_marks.clear();
}

void glass_mark_window(float tint)
{
    if (ui_glass()) s_marks.push_back({ ImGui::GetCurrentWindow()->ID, tint });
}

void glass_mark_list(const ImDrawList* list, ImVec2 pos, ImVec2 size,
                     float round, float dim, float alpha)
{
    if (ui_glass()) s_list_marks.push_back({ list, pos, size, round, dim, alpha });
}

void glass_render(ImDrawData* draw_data, int fb_w, int fb_h)
{
    if (!ui_glass() || fb_w <= 0 || fb_h <= 0) {
        ImGui_ImplOpenGL3_RenderDrawData(draw_data);
        return;
    }

    // Which of this frame's draw lists belong to a pane.
    static std::vector<Pane> panes;
    panes.clear();
    const ImGuiContext& g     = *ImGui::GetCurrentContext();
    const ImGuiWindow*  modal = ImGui::GetTopMostPopupModal();
    const ImVec2        k     = draw_data->FramebufferScale;
    for (const ImGuiWindow* w : g.Windows) {
        if (!w->Active || w->Hidden) continue;
        float tint = -1.0f;
        // A window inside a popup is part of it, not another pane.
        if ((w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) &&
            !(w->Flags & ImGuiWindowFlags_ChildWindow))
            tint = POPUP_TINT;
        for (const Mark& m : s_marks)
            if (m.window == w->ID) tint = m.tint;
        if (tint < 0.0f) continue;
        panes.push_back({ w->DrawList, { w->Pos.x * k.x, w->Pos.y * k.y },
                          { w->Size.x * k.x, w->Size.y * k.y },
                          w->WindowRounding * k.x, k.x, tint_now(tint),
                          w == modal ? MODAL_DIM * g.DimBgRatio : 0.0f, 1.0f });
    }
    for (const ListMark& m : s_list_marks)
        panes.push_back({ m.list, { m.pos.x * k.x, m.pos.y * k.y },
                          { m.size.x * k.x, m.size.y * k.y },
                          m.round * k.x, k.x, tint_now(POPUP_TINT), m.dim, m.alpha });
    if (panes.empty()) {
        ImGui_ImplOpenGL3_RenderDrawData(draw_data);
        return;
    }

    GLint target = 0;
    glGetIntegerv(gl3::FRAMEBUFFER_BINDING, &target);
    const bool sized = resize(fb_w, fb_h);
    gl3::BindFramebuffer(gl3::FRAMEBUFFER, (GLuint)target);
    if (!sized) {
        // Off for good, and the popups solid from the next frame on.
        gcs_log("glass: not available on this driver, dialogs are solid");
        g_ui_glass_ok = false;
        s_state = -1;
        apply_global_theme(ImGui::GetStyle());
        ImGui_ImplOpenGL3_RenderDrawData(draw_data);
        return;
    }

    // The same frame in runs, a pane painted before each run that starts with
    // a glass window.
    ImDrawData part = *draw_data;
    part.CmdLists.resize(0);
    const auto flush = [&] {
        if (part.CmdLists.empty()) return;
        part.CmdListsCount = part.CmdLists.Size;
        ImGui_ImplOpenGL3_RenderDrawData(&part);
        part.CmdLists.resize(0);
    };
    for (ImDrawList* list : draw_data->CmdLists) {
        for (const Pane& p : panes)
            if (p.list == list) {
                flush();
                draw_pane(p, (GLuint)target);
                break;
            }
        part.CmdLists.push_back(list);
    }
    flush();
    glDisable(GL_SCISSOR_TEST);   // the next frame's clear is of the whole screen
    glDisable(GL_BLEND);
    gl3::BindVertexArray(0);
    gl3::UseProgram(0);
    glBindTexture(GL_TEXTURE_2D, 0);
}
