// Quest (Android) build: the VR layer's HLSL shaders translated by hand to GLSL ES 3.20. D3DCompile finds the
// translation by a piece of the HLSL source that is unique to it and the entry point. If an HLSL source is changed,
// its translation here must be changed the same way (an unknown source fails to compile and is logged).
//
// Conventions (d3d11_gl.cpp): vertex inputs at the location of their input layout element; constant buffer bN at
// uniform block binding N (std140, row_major as the HLSL); texture tN at unit N. A vertex shader's entry is vs_main():
// the layer's main() calls it and then turns D3D's clip space into GL's (depth 0..1 -> -1..1, y flipped for the
// render targets read back as textures: u_yflip).
#include <d3dcompiler.h>
#include <cstring>
#include <string>
#include "../core/psx.h"

namespace {

const char *PRELUDE = R"(#version 320 es
precision highp float;
precision highp int;
precision highp usampler2D;
precision highp sampler2D;
precision highp sampler2DArray;
)";
const char *VS_MAIN = R"(
uniform float u_yflip;
void main() {
    vs_main();
    gl_Position.y *= u_yflip;
    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;
}
)";

// ---- vr_main.cpp: textured quad / disc
const char *QUAD_CB = R"(
layout(std140, binding = 0) uniform CB0 { layout(row_major) mat4 mvp; vec4 uvr; };
)";
const char *QUAD_VS = R"(
out vec2 v_uv;
out vec2 v_lc;
void vs_main() {
    const vec2 c[6] = vec2[6](vec2(-1, -1), vec2(-1, 1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(1, -1));
    vec2 p = c[gl_VertexID];
    gl_Position = mvp * vec4(p, 0, 1);
    v_uv = uvr.xy + vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5) * uvr.zw;
    v_lc = p;
}
)";
const char *QUAD_PS = R"(
layout(binding = 0) uniform sampler2D tex;
in vec2 v_uv;
in vec2 v_lc;
out vec4 o_col;
void main() { o_col = texture(tex, v_uv); }
)";
const char *QUAD_PS_DISC = R"(
layout(binding = 0) uniform sampler2D tex;
in vec2 v_uv;
in vec2 v_lc;
out vec4 o_col;
void main() {
    float r = length(v_lc);
    if (r > 1.0) discard;
    vec4 c = texture(tex, v_uv);
    c.rgb *= clamp((1.0 - r) * 10.0, 0.0, 1.0);
    o_col = c;
}
)";

// ---- scene.cpp: the PS1 world (VRAM texturing, texture pack pictures)
const char *SCENE_CB = R"(
layout(std140, binding = 0) uniform CB0 {
    layout(row_major) mat4 mvp; uint draw_pass; uint srgb; uint fog_on; uint pad0;
    vec4 fog_color; float fog_start; float fog_end; vec2 pad1;
};
)";
const char *SCENE_VS = R"(
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_col;
layout(location = 3) in uvec4 a_attr;
layout(location = 4) in float a_bias;
layout(location = 5) in uvec4 a_hd;
out vec2 v_uv;
out vec4 v_col;
flat out uvec4 v_attr;
out float v_fog;
flat out uvec4 v_hd;
void vs_main() {
    gl_Position = mvp * vec4(a_pos, 1);
    gl_Position.z -= a_bias * 0.03 / max(gl_Position.w, 0.05);
    v_uv = a_uv; v_col = a_col; v_attr = a_attr; v_hd = a_hd;
    float f = fog_on != 0u ? clamp((length(a_pos.xz) - fog_start) / (fog_end - fog_start), 0.0, 1.0) : 0.0;
    v_fog = f * f * (3.0 - 2.0 * f);
}
)";
const char *SCENE_PS = R"(
layout(binding = 0) uniform usampler2D vram;
layout(binding = 1) uniform sampler2DArray hdtex;
in vec2 v_uv;
in vec4 v_col;
flat in uvec4 v_attr;
in float v_fog;
flat in uvec4 v_hd;
out vec4 o_col;
uint fetch(int x, int y) { return texelFetch(vram, ivec2(x & 1023, y & 511), 0).x; }
uint fetch_atlas(int x, int y) { return texelFetch(vram, ivec2(x & 1023, 512 + (y & 511)), 0).x; }
void main() {
    uint a = v_attr.x;
    bool textured = ((a >> 22) & 1u) != 0u, raw = ((a >> 23) & 1u) != 0u, semi = ((a >> 24) & 1u) != 0u;
    vec3 rgb = v_col.rgb;
    bool stp = true;
    float hscale = float(v_hd.y >> 16) / 256.0;
    vec2 hoff = vec2(float(int(v_hd.z << 16) >> 16), float(int(v_hd.z) >> 16));
    vec2 huv = (v_uv + hoff) * hscale;
    vec2 hdx = dFdx(huv), hdy = dFdy(huv);
    bool hd_on = textured && ((v_hd.y >> 8) & 1u) != 0u;
    vec4 hdc = vec4(0);
    if (hd_on) {
        uint lim0 = v_attr.w;
        float lod = clamp(log2(max(max(length(hdx), length(hdy)), 1e-6)), 0.0, 5.0);
        float m = 0.5 * exp2(ceil(lod));
        vec2 lo = (vec2(float(lim0 & 255u), float((lim0 >> 8) & 255u)) + hoff) * hscale;
        vec2 hi = (vec2(float(((lim0 >> 16) & 255u) + 1u), float((lim0 >> 24) + 1u)) + hoff) * hscale;
        lo = max(lo, vec2(0)) + m;
        hi = min(hi, vec2(float(v_hd.w & 65535u), float(v_hd.w >> 16)) * hscale) - m;
        vec2 c = clamp(huv, min(lo, (lo + hi) * 0.5), max(hi, (lo + hi) * 0.5));
        vec2 base = vec2(float(v_hd.x & 65535u), float(v_hd.x >> 16));
        hdc = textureGrad(hdtex, vec3((base + c) / 2048.0, float(v_hd.y & 255u)), hdx / 2048.0, hdy / 2048.0);
    }
    if (textured) {
        int u = int(floor(v_uv.x + 0.001)), v = int(floor(v_uv.y + 0.001));
        uint lim = v_attr.w;
        u = clamp(u, int(lim & 255u), int((lim >> 16) & 255u));
        v = clamp(v, int((lim >> 8) & 255u), int(lim >> 24));
        uint tw = v_attr.z;
        int mx = int(tw & 31u) * 8, my = int((tw >> 5) & 31u) * 8, ox = int((tw >> 10) & 31u) * 8, oy = int((tw >> 15) & 31u) * 8;
        u = (u & ~mx) | (ox & mx);
        v = (v & ~my) | (oy & my);
        int tx = int(a & 1023u), ty = int((a >> 10) & 511u), depth = int((a >> 20) & 3u);
        int cx = int(v_attr.y & 1023u), cy = int((v_attr.y >> 10) & 511u);
        uint texel;
        if (depth == 0) {
            uint w = fetch(tx + (u >> 2), ty + v);
            texel = fetch(cx + int((w >> uint((u & 3) * 4)) & 15u), cy);
        } else if (depth == 1) {
            uint w = fetch(tx + (u >> 1), ty + v);
            texel = fetch(cx + int((w >> uint((u & 1) * 8)) & 255u), cy);
        } else if (((a >> 19) & 1u) != 0u) {
            texel = fetch_atlas(tx + u, ty + v);
        } else {
            texel = fetch(tx + u, ty + v);
        }
        vec3 t;
        if (hd_on) {
            if (hdc.a < 0.25) discard;
            t = hdc.rgb / hdc.a;
            stp = texel != 0u && ((texel >> 15) & 1u) != 0u;
        } else {
            if (texel == 0u) discard;
            stp = ((texel >> 15) & 1u) != 0u;
            t = vec3(float(texel & 31u), float((texel >> 5) & 31u), float((texel >> 10) & 31u)) / 31.0;
        }
        rgb = raw ? t : clamp(t * v_col.rgb * (255.0 / 128.0), 0.0, 1.0);
    }
    bool is_semi = semi && stp;
    if (draw_pass == 0u && is_semi) discard;
    if (draw_pass == 1u && !is_semi) discard;
    uint blend = (a >> 25) & 3u;
    if (is_semi && blend != 0u) rgb *= 1.0 - v_fog;
    else rgb = mix(rgb, fog_color.rgb, v_fog);
    if (srgb != 0u) rgb = pow(max(rgb, vec3(0)), vec3(2.2));
    o_col = vec4(rgb, 1);
}
)";

// ---- vr_hands.cpp: lit boxes (hands, magazines)
const char *HANDS_CB = R"(
layout(std140, binding = 0) uniform CB0 { layout(row_major) mat4 vp; uint srgb; uint additive; uvec2 pad; };
)";
const char *HANDS_VS = R"(
layout(location = 0) in vec3 a_p;
layout(location = 1) in vec3 a_n;
layout(location = 2) in vec4 a_c;
out vec3 v_n;
out vec4 v_c;
void vs_main() { gl_Position = vp * vec4(a_p, 1); v_n = a_n; v_c = a_c; }
)";
const char *HANDS_PS = R"(
in vec3 v_n;
in vec4 v_c;
out vec4 o_col;
void main() {
    vec3 c = v_c.rgb;
    if (additive == 0u) {
        vec3 n = normalize(v_n);
        vec3 sun = normalize(vec3(0.35, 0.85, 0.4));
        float d = dot(n, sun);
        float wrap = clamp((d + 0.35) / 1.35, 0.0, 1.0);
        float sky = 0.5 + 0.5 * n.y;
        vec3 light = (vec3(0.85, 0.88, 1.0) * wrap * 0.75 + mix(vec3(0.22, 0.2, 0.2), vec3(0.30, 0.33, 0.42), sky)) * 0.7;
        vec3 sss = vec3(0.25, 0.06, 0.03) * clamp(1.0 - abs(d), 0.0, 1.0) * v_c.a;
        c = c * light + c * sss;
    }
    if (srgb != 0u) c = pow(clamp(c, 0.0, 1.0), vec3(2.2));
    o_col = vec4(c * (additive != 0u ? v_c.a : 1.0), 1);
}
)";

// ---- vr_hands.cpp: the textured weapon models
const char *GUN_VS = R"(
layout(location = 0) in vec3 a_p;
layout(location = 1) in vec3 a_n;
layout(location = 2) in vec2 a_uv;
out vec3 v_n;
out vec2 v_uv;
void vs_main() { gl_Position = vp * vec4(a_p, 1); v_n = a_n; v_uv = a_uv; }
)";
const char *GUN_PS = R"(
layout(binding = 0) uniform sampler2D tex;
in vec3 v_n;
in vec2 v_uv;
out vec4 o_col;
void main() {
    vec4 t = texture(tex, v_uv);
    if (t.a < 0.5) discard;
    vec3 n = normalize(v_n);
    vec3 sun = normalize(vec3(0.35, 0.85, 0.4));
    float wrap = clamp((dot(n, sun) + 0.35) / 1.35, 0.0, 1.0);
    float sky = 0.5 + 0.5 * n.y;
    vec3 light = (vec3(0.85, 0.88, 1.0) * wrap * 0.75 + mix(vec3(0.22, 0.2, 0.2), vec3(0.30, 0.33, 0.42), sky)) * 1.1;
    vec3 c = t.rgb * light;
    if (srgb != 0u) c = pow(clamp(c, 0.0, 1.0), vec3(2.2));
    o_col = vec4(c, 1);
}
)";

// ---- vr_glove.cpp: the hand model (skin, Ark's leather jacket, shirt cuff)
const char *GLOVE_CB = R"(
layout(std140, binding = 0) uniform CB0 { layout(row_major) mat4 vp; uint srgb; uvec3 pad; };
)";
const char *GLOVE_VS = R"(
layout(location = 0) in vec3 a_p;
layout(location = 1) in vec3 a_n;
layout(location = 2) in vec4 a_t;
layout(location = 3) in vec2 a_uv;
out vec3 v_n;
out vec4 v_t;
out vec2 v_uv;
void vs_main() { gl_Position = vp * vec4(a_p, 1); v_n = a_n; v_t = a_t; v_uv = a_uv; }
)";
const char *GLOVE_PS = R"(
in vec3 v_n;
in vec4 v_t;
in vec2 v_uv;
out vec4 o_col;
void main() {
    float m = v_uv.x < 0.5 ? 0.0 : v_uv.x < 1.5 ? 1.0 : 2.0;
    vec3 skin = vec3(0.78, 0.56, 0.43), robe = vec3(0.15, 0.13, 0.11), gold = vec3(0.30, 0.29, 0.27);
    vec3 c = m < 1.0 ? mix(skin, robe, m) : mix(robe, gold, m - 1.0);
    vec3 n = normalize(v_n);
    vec3 sun = normalize(vec3(0.35, 0.85, 0.4));
    float d = dot(n, sun);
    float wrap = clamp((d + 0.4) / 1.4, 0.0, 1.0);
    float sky = 0.5 + 0.5 * n.y;
    vec3 light = (vec3(0.85, 0.88, 1.0) * wrap * 0.8 + mix(vec3(0.22, 0.2, 0.2), vec3(0.30, 0.33, 0.42), sky)) * 0.62;
    float skin_amt = clamp(1.0 - m, 0.0, 1.0);
    vec3 sss = vec3(0.32, 0.10, 0.05) * clamp(1.0 - abs(d), 0.0, 1.0) * skin_amt;
    vec3 h = normalize(sun + vec3(0, 0.2, 1));
    float spec = pow(clamp(dot(n, h), 0.0, 1.0), m > 1.5 ? 40.0 : 16.0) * (m > 1.5 ? 0.08 : 0.05 * skin_amt) * clamp(d * 4.0, 0.0, 1.0);
    c = c * light + c * sss + spec;
    if (srgb != 0u) c = pow(clamp(c, 0.0, 1.0), vec3(2.2));
    o_col = vec4(c, 1);
}
)";

struct Entry {
    const char *key;    // a piece of the HLSL source
    const char *entry;  // its entry point
    bool vs;
    const char *cb;     // the constant buffers (both stages)
    const char *body;
};
const Entry ENTRIES[] = {
    {"row_major float4x4 mvp; float4 uvr;", "vs_main", true, QUAD_CB, QUAD_VS},
    {"row_major float4x4 mvp; float4 uvr;", "ps_main", false, QUAD_CB, QUAD_PS},
    {"Texture2DArray<float4> hdtex", "vs_main", true, SCENE_CB, SCENE_VS},
    {"Texture2DArray<float4> hdtex", "ps_main", false, SCENE_CB, SCENE_PS},
    {"float3 n : NORMAL; float4 c : COLOR;", "vs_main", true, HANDS_CB, HANDS_VS},
    {"float3 n : NORMAL; float4 c : COLOR;", "ps_main", false, HANDS_CB, HANDS_PS},
    {"float3 n : NORMAL; float2 uv : TEXCOORD;", "vs_main", true, HANDS_CB, GUN_VS},
    {"float3 n : NORMAL; float2 uv : TEXCOORD;", "ps_main", false, HANDS_CB, GUN_PS},
    {"float4 t : TANGENT", "vs_main", true, GLOVE_CB, GLOVE_VS},
    {"float4 t : TANGENT", "ps_main", false, GLOVE_CB, GLOVE_PS},
};

}  // namespace

HRESULT D3DCompile(const void *src, size_t len, LPCSTR name, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR entry,
                   LPCSTR target, UINT, UINT, ID3DBlob **code, ID3DBlob **errors) {
    std::string s((const char *)src, len);
    if (errors) *errors = nullptr;
    for (const Entry &e : ENTRIES) {
        if (s.find(e.key) == std::string::npos || strcmp(e.entry, entry)) continue;
        ID3DBlob *b = new ID3DBlob;
        b->data = std::string(PRELUDE) + e.cb + e.body + (e.vs ? VS_MAIN : "");
        *code = b;
        return S_OK;
    }
    psx::logf("D3DCompile (GLSL): no translation for %s %s (%s)", name ? name : "?", entry, target);
    if (errors) {
        ID3DBlob *b = new ID3DBlob;
        b->data = "no GLSL translation for this shader";
        *errors = b;
    }
    return E_FAIL;
}
