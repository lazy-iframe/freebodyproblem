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

// frontend/components/sidebar_left/sensors/coverage_sphere.cpp
//
// The compass calibration's coverage, drawn as a shell around the vehicle,
// with the vehicle inside it at its current attitude.

#include "frontend/components/sidebar_left/sensors/sensors_internal.hpp"
#include <cmath>
#include <cstdio>

namespace sensors_tab {

// ── The coverage sphere ──────────────────────────────────────────────────────
//
// MAG_CAL_PROGRESS carries 80 bits, one for each section of the sphere of
// directions the compass has been turned through — ArduPilot's geodesic grid,
// an icosahedron cut once. A percentage says how much is left; this says which
// part, which is the thing the operator can actually act on.
//
// Drawn rather than modelled: 80 triangles, projected orthographically, painted
// far-to-near so the far side shows through the near one.
//
// The mask is in body frame: a section is lit when the field, seen from the
// airframe, has pointed out through it. So the shell is fixed to the airframe,
// and it is drawn that way: the shell, its axis labels and a small aircraft at
// its centre are all turned by the vehicle's roll and pitch, together, so a
// gap always stays over the part of the airframe it belongs to. Tilting the
// vehicle tilts the drawing with it.
//
// Heading is left out on purpose, and the view follows the vehicle's heading.
// The heading is what this calibration is for: until it is done the estimate
// comes from the uncalibrated compass, and drawing it would be showing the
// operator the very thing that is not yet known. Roll and pitch come from the
// accelerometers and gyros and do not depend on the compass.

static float s_sphere_yaw   = 0.6f;
static float s_sphere_pitch = 0.35f;
// Off: the drawing holds still in body frame, level, nose at NOSE — the shell
// as it was before it followed the vehicle. Some find a still target easier to read
// while turning the airframe in their hands.
static bool  s_live_attitude = false;

// The aircraft at the centre, in body frame (x nose, y right, z down), in
// sphere radii. Flat plates, each convex, so each fills in one call.
//
// Plates that cross are cut along the line where they meet, so no two plates
// of different colours share a centroid: two that did would be the same depth
// from every angle, and the painter's sort would pick between them on
// rounding, a different one each frame as the attitude jitters.
struct Plate { int n; float v[4][3]; bool flat; };
static const Plate kPlane[] = {
    // Fuselage, flat: left and right halves.
    { 4, { { 0.62f, 0.f, 0.f }, { 0.44f, 0.065f, 0.f },
           { -0.56f, 0.03f, 0.f }, { -0.56f, 0.f, 0.f } }, true },
    { 4, { { 0.62f, 0.f, 0.f }, { -0.56f, 0.f, 0.f },
           { -0.56f, -0.03f, 0.f }, { 0.44f, -0.065f, 0.f } }, true },
    // Fuselage, upright: top and bottom halves.
    { 4, { { 0.62f, 0.f, 0.f }, { 0.44f, 0.f, -0.065f },
           { -0.56f, 0.f, -0.03f }, { -0.56f, 0.f, 0.f } }, false },
    { 4, { { 0.62f, 0.f, 0.f }, { -0.56f, 0.f, 0.f },
           { -0.56f, 0.f, 0.03f }, { 0.44f, 0.f, 0.065f } }, false },
    // Wing halves, from the centreline out.
    { 4, { { 0.16f, 0.f, 0.f }, { 0.07f, 0.66f, 0.f },
           { -0.06f, 0.66f, 0.f }, { -0.10f, 0.f, 0.f } }, true },
    { 4, { { 0.16f, 0.f, 0.f }, { -0.10f, 0.f, 0.f },
           { -0.06f, -0.66f, 0.f }, { 0.07f, -0.66f, 0.f } }, true },
    // Tailplane halves.
    { 4, { { -0.40f, 0.f, 0.f }, { -0.40f, 0.24f, 0.f },
           { -0.52f, 0.24f, 0.f }, { -0.52f, 0.f, 0.f } }, true },
    { 4, { { -0.40f, 0.f, 0.f }, { -0.52f, 0.f, 0.f },
           { -0.52f, -0.24f, 0.f }, { -0.40f, -0.24f, 0.f } }, true },
    // Fin, standing up (-z).
    { 4, { { -0.36f, 0.f, 0.f }, { -0.48f, 0.f, -0.26f },
           { -0.58f, 0.f, -0.26f }, { -0.56f, 0.f, 0.f } }, false },
};

// The aircraft, its plates painted far-to-near. The flat plates are shaded by
// which face is towards the viewer — the top light, the belly dark — so that
// an inverted vehicle reads as inverted and not as one seen from above. The
// shade is blended across edge-on rather than switched there, or jitter in the
// attitude would flash the wing between the two.
template <typename Project>
static void draw_aircraft(ImDrawList* dl, const Project& project, float radius)
{
    constexpr int kPlates = (int)(sizeof(kPlane) / sizeof(kPlane[0]));
    struct Drawn { ImVec2 p[4]; int n; float depth; bool flat; };
    Drawn drawn[kPlates];

    // Where the airframe's "up" (-z) ends up, in depth: +1 when the top of the
    // aircraft faces the viewer squarely, -1 for the belly, 0 edge-on.
    const float up[3] = { 0.f, 0.f, -1.f }, zero[3] = { 0.f, 0.f, 0.f };
    ImVec2 ignore; float d_up, d_zero;
    project(up, ignore, d_up);
    project(zero, ignore, d_zero);
    float t = 0.5f + 0.5f * (d_up - d_zero) / 0.35f;   // full shade by ~20°
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);

    for (int i = 0; i < kPlates; ++i) {
        Drawn& d = drawn[i];
        d.n = kPlane[i].n; d.flat = kPlane[i].flat;
        d.depth = 0.0f;
        for (int k = 0; k < d.n; ++k) {
            float dk;
            project(kPlane[i].v[k], d.p[k], dk);
            d.depth += dk / d.n;
        }
    }
    for (int i = 1; i < kPlates; ++i) {
        Drawn d = drawn[i];
        int j = i - 1;
        while (j >= 0 && drawn[j].depth > d.depth) { drawn[j + 1] = drawn[j]; --j; }
        drawn[j + 1] = d;
    }

    const ImVec4 a = col_ok();
    const float k     = 0.45f + 0.55f * t;              // belly 0.45 … top 1
    const ImU32 flat  = ImGui::GetColorU32(ImVec4(a.x * k, a.y * k, a.z * k, 1.0f));
    const ImU32 side  = ImGui::GetColorU32(ImVec4(a.x * 0.72f, a.y * 0.72f,
                                                  a.z * 0.72f, 1.0f));
    const ImU32 line  = ImGui::GetColorU32(ImVec4(0.f, 0.f, 0.f, 0.55f));
    const float w     = radius > 60.0f ? 1.0f : 0.75f;

    for (const Drawn& d : drawn) {
        const ImU32 fill = d.flat ? flat : side;
        dl->AddConvexPolyFilled(d.p, d.n, fill);
        dl->AddPolyline(d.p, d.n, line, ImDrawFlags_Closed, w);
    }
}

void draw_coverage_sphere(const uint8_t* mask, float height, const VehicleState* vs)
{
    const GeodesicSection* sections = geodesic_sections();

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float  width  = ImGui::GetContentRegionAvail().x;
    ImGui::InvisibleButton("##mag_sphere", { width, height });

    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        const ImVec2 d = ImGui::GetIO().MouseDelta;
        s_sphere_yaw   += d.x * 0.012f;
        // Minus: the sphere follows the cursor. Dragging down brings the near
        // face down and the top of the sphere towards the viewer, which is what
        // a hand on a globe does.
        s_sphere_pitch -= d.y * 0.012f;
        if (s_sphere_pitch >  1.45f) s_sphere_pitch =  1.45f;
        if (s_sphere_pitch < -1.45f) s_sphere_pitch = -1.45f;
    }

    const ImVec2 centre { origin.x + width * 0.5f, origin.y + height * 0.5f };
    const float  radius = (width < height ? width : height) * 0.44f;

    const float cy = cosf(s_sphere_yaw),   sy = sinf(s_sphere_yaw);
    const float cp = cosf(s_sphere_pitch), sp = sinf(s_sphere_pitch);

    // The vehicle's roll and pitch, heading left out (see the note at the
    // top). With no ATTITUDE yet, or with live attitude turned off, the
    // drawing stays level.
    float roll = 0.0f, pitch = 0.0f;
    if (s_live_attitude && vs && vs->has_attitude) {
        constexpr float kDeg2Rad = 3.14159265f / 180.0f;
        roll  = vs->roll  * kDeg2Rad;
        pitch = vs->pitch * kDeg2Rad;
    }
    const float cr = cosf(roll),  sr = sinf(roll);
    const float ct = cosf(pitch), st_ = sinf(pitch);

    // Body frame in, screen out. First the airframe's roll (about x) and pitch
    // (about y) take it to a level frame that keeps its heading; then the
    // view's yaw about down and pitch about its right. What is left of x
    // points at the viewer and serves as depth.
    auto project = [&](const float* v, ImVec2& out, float& depth) {
        const float bx =  v[0];
        const float by =  v[1] * cr - v[2] * sr;
        const float bz =  v[1] * sr + v[2] * cr;
        const float lx =  bx * ct + bz * st_;
        const float ly =  by;
        const float lz = -bx * st_ + bz * ct;

        const float x1 =  lx * cy - ly * sy;
        const float y1 =  lx * sy + ly * cy;
        const float z1 =  lz;
        const float x2 =  x1 * cp + z1 * sp;
        const float z2 = -x1 * sp + z1 * cp;
        out   = { centre.x + radius * y1, centre.y + radius * z2 };
        depth = x2;
    };

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddCircleFilled(centre, radius * 1.02f,
                        ImGui::GetColorU32(bg_param_list()), 48);

    struct Facet { ImVec2 p[3]; float depth; int index; };
    Facet facets[GEODESIC_SECTION_COUNT];
    for (int s = 0; s < GEODESIC_SECTION_COUNT; ++s) {
        Facet& f = facets[s];
        f.index  = s;
        f.depth  = 0.0f;
        for (int k = 0; k < 3; ++k) {
            float d;
            project(sections[s].v[k], f.p[k], d);
            f.depth += d / 3.0f;
        }
    }

    // Painter's algorithm, far first. An insertion sort over eighty facets is
    // nothing next to the eighty filled triangles that follow it.
    for (int i = 1; i < GEODESIC_SECTION_COUNT; ++i) {
        Facet f = facets[i];
        int j = i - 1;
        while (j >= 0 && facets[j].depth > f.depth) { facets[j + 1] = facets[j]; --j; }
        facets[j + 1] = f;
    }

    const ImVec4 lit   = col_ok();
    const ImVec4 unlit = col_no_link_muted();
    const ImU32  edge  = ImGui::GetColorU32(col_separator());

    auto draw_facet = [&](const Facet& f) {
        const bool covered = geodesic_section_covered(mask, f.index);
        const bool near_   = f.depth >= 0.0f;

        // The far side is drawn faint rather than not at all: a gap behind the
        // vehicle is exactly the one the operator cannot see, and making them
        // orbit the view to find it defeats the point of drawing it. The near
        // side is kept translucent enough for the aircraft to show through.
        ImVec4 c = covered ? lit : unlit;
        c.w = near_ ? (covered ? 0.62f : 0.38f)
                    : (covered ? 0.30f : 0.14f);

        ImVec2 pts[3] = { f.p[0], f.p[1], f.p[2] };
        dl->AddConvexPolyFilled(pts, 3, ImGui::GetColorU32(c));
        if (near_)
            dl->AddPolyline(pts, 3, edge, ImDrawFlags_Closed, 1.0f);
    };

    // Far half of the shell, then the aircraft inside it, then the near half.
    int first_near = 0;
    while (first_near < GEODESIC_SECTION_COUNT && facets[first_near].depth < 0.0f)
        draw_facet(facets[first_near++]);

    draw_aircraft(dl, project, radius);

    for (int i = first_near; i < GEODESIC_SECTION_COUNT; ++i)
        draw_facet(facets[i]);

    dl->AddCircle(centre, radius * 1.02f, ImGui::GetColorU32(col_separator()),
                  48, 1.0f);

    // Which way the vehicle is facing in all this. Only the ends pointing at
    // the viewer are labelled; the others are behind the sphere.
    struct Axis { float v[3]; const char* name; };
    const Axis axes[] = {
        { {  1.f,  0.f,  0.f }, "NOSE"  },
        { {  0.f,  1.f,  0.f }, "RIGHT" },
        { {  0.f,  0.f,  1.f }, "DOWN"  },
    };
    for (const Axis& a : axes) {
        ImVec2 p; float d;
        project(a.v, p, d);
        if (d < 0.0f) continue;
        const ImVec2 at { p.x + 4.0f, p.y - ImGui::GetTextLineHeight() * 0.5f };
        dl->AddText(at, ImGui::GetColorU32(accent_col()), a.name);
    }

    ImGui::TextDisabled("%d / %d sections \xe2\x80\x94 drag to turn",
                        geodesic_covered_count(mask), GEODESIC_SECTION_COUNT);
    ImGui::Checkbox("Live attitude##mag_sphere", &s_live_attitude);
}

} // namespace sensors_tab
