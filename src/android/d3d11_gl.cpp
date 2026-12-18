// COMPARISON BUILD ONLY (android/build_apk.sh noopt): the Direct3D 11 over OpenGL ES layer as it was before the
// performance work of 15 Dec (no state cache, clears done at once, no depth discard), to compare the picture.
// Quest (Android) build: the Direct3D 11 calls of the VR layer over OpenGL ES 3.2 (see include/d3d11.h).
//
// Picture orientation: in D3D a render target's first memory row is the top of the picture; in GL the bottom. Every
// render target that is later read as a texture (the HUD, the telescopic sight, the ghosts) is drawn upside down in
// GL terms (u_yflip -1), so that its memory is laid out as D3D's and the code that samples it is unchanged; the OpenXR
// swapchain images (external) are drawn the GL way (u_yflip +1), as the runtime shows them. Copies between the two
// kinds flip the rows. Depth: D3D's 0..1 clip range is turned into GL's -1..1 in the vertex shaders (shaders_gl.cpp).
#include <d3d11.h>
#include <d3dcompiler.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <algorithm>
#include <map>
#include <vector>
#include "../core/psx.h"

#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif

namespace {

struct GlFmt { GLenum internal, format, type; int bpp; bool integer; };
GlFmt gl_format(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return {GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, false};
    case DXGI_FORMAT_R16_UINT: return {GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT, 2, true};
    case DXGI_FORMAT_D32_FLOAT: return {GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, 4, false};
    case DXGI_FORMAT_R32_FLOAT: return {GL_R32F, GL_RED, GL_FLOAT, 4, false};
    case DXGI_FORMAT_R32_UINT: return {GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, 4, true};
    default: return {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4, false};
    }
}
bool is_srgb(DXGI_FORMAT f) { return f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB; }
bool is_bgra(DXGI_FORMAT f) { return f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB; }

// ---- the context's state (as D3D keeps it), applied at each draw
struct State {
    ID3D11VertexShader *vs = nullptr;
    ID3D11PixelShader *ps = nullptr;
    ID3D11InputLayout *layout = nullptr;
    ID3D11Buffer *vb = nullptr;
    UINT vb_stride = 0, vb_offset = 0;
    ID3D11Buffer *ib = nullptr;
    DXGI_FORMAT ib_fmt = DXGI_FORMAT_R32_UINT;
    UINT ib_offset = 0;
    D3D11_PRIMITIVE_TOPOLOGY topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    ID3D11Buffer *vs_cb[4] = {}, *ps_cb[4] = {};
    ID3D11ShaderResourceView *srv[8] = {};
    ID3D11SamplerState *smp[8] = {};
    ID3D11RenderTargetView *rtv = nullptr;
    ID3D11DepthStencilView *dsv = nullptr;
    D3D11_VIEWPORT vp = {0, 0, 1, 1, 0, 1};
    ID3D11BlendState *bs = nullptr;
    float factor[4] = {1, 1, 1, 1};
    ID3D11DepthStencilState *ds = nullptr;
    ID3D11RasterizerState *rs = nullptr;
} S;

GLuint g_vao = 0, g_read_fbo = 0, g_draw_fbo = 0;
std::map<std::pair<GLuint, GLuint>, GLuint> g_fbos;  // (colour texture, depth texture) -> framebuffer
struct Prog { GLuint prog; GLint yflip; };
std::map<std::pair<GLuint, GLuint>, Prog> g_progs;  // (vertex shader, fragment shader) -> program
GLuint g_default_sampler = 0;

GLuint fbo_for(GLuint color, GLuint depth) {
    auto key = std::make_pair(color, depth);
    auto it = g_fbos.find(key);
    if (it != g_fbos.end()) return it->second;
    GLuint f;
    glGenFramebuffers(1, &f);
    glBindFramebuffer(GL_FRAMEBUFFER, f);
    if (color) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
    if (depth) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth, 0);
    GLenum db = color ? GL_COLOR_ATTACHMENT0 : GL_NONE;
    glDrawBuffers(1, &db);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) psx::logf("d3dgl: framebuffer %u/%u incomplete %04x", color, depth, st);
    g_fbos[key] = f;
    return f;
}
void forget_texture(GLuint t) {
    for (auto it = g_fbos.begin(); it != g_fbos.end();) {
        if (it->first.first == t || it->first.second == t) {
            glDeleteFramebuffers(1, &it->second);
            it = g_fbos.erase(it);
        } else {
            ++it;
        }
    }
}

GLuint compile(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        psx::logf("d3dgl: shader compile failed: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}
Prog *program(ID3D11VertexShader *vs, ID3D11PixelShader *ps) {
    if (!vs || !ps || !vs->gl || !ps->gl) return nullptr;
    auto key = std::make_pair(vs->gl, ps->gl);
    auto it = g_progs.find(key);
    if (it != g_progs.end()) return &it->second;
    GLuint p = glCreateProgram();
    glAttachShader(p, vs->gl);
    glAttachShader(p, ps->gl);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        psx::logf("d3dgl: program link failed: %s", log);
        glDeleteProgram(p);
        g_progs[key] = {0, -1};
        return &g_progs[key];
    }
    g_progs[key] = {p, glGetUniformLocation(p, "u_yflip")};
    return &g_progs[key];
}

GLenum blend_factor(D3D11_BLEND b) {
    switch (b) {
    case D3D11_BLEND_ZERO: return GL_ZERO;
    case D3D11_BLEND_ONE: return GL_ONE;
    case D3D11_BLEND_SRC_COLOR: return GL_SRC_COLOR;
    case D3D11_BLEND_INV_SRC_COLOR: return GL_ONE_MINUS_SRC_COLOR;
    case D3D11_BLEND_SRC_ALPHA: return GL_SRC_ALPHA;
    case D3D11_BLEND_INV_SRC_ALPHA: return GL_ONE_MINUS_SRC_ALPHA;
    case D3D11_BLEND_DEST_ALPHA: return GL_DST_ALPHA;
    case D3D11_BLEND_INV_DEST_ALPHA: return GL_ONE_MINUS_DST_ALPHA;
    case D3D11_BLEND_DEST_COLOR: return GL_DST_COLOR;
    case D3D11_BLEND_INV_DEST_COLOR: return GL_ONE_MINUS_DST_COLOR;
    case D3D11_BLEND_BLEND_FACTOR: return GL_CONSTANT_COLOR;
    case D3D11_BLEND_INV_BLEND_FACTOR: return GL_ONE_MINUS_CONSTANT_COLOR;
    default: return GL_ONE;
    }
}
GLenum blend_op(D3D11_BLEND_OP o) {
    switch (o) {
    case D3D11_BLEND_OP_SUBTRACT: return GL_FUNC_SUBTRACT;
    case D3D11_BLEND_OP_REV_SUBTRACT: return GL_FUNC_REVERSE_SUBTRACT;
    case D3D11_BLEND_OP_MIN: return GL_MIN;
    case D3D11_BLEND_OP_MAX: return GL_MAX;
    default: return GL_FUNC_ADD;
    }
}
GLenum compare(D3D11_COMPARISON_FUNC f) {
    switch (f) {
    case D3D11_COMPARISON_NEVER: return GL_NEVER;
    case D3D11_COMPARISON_LESS: return GL_LESS;
    case D3D11_COMPARISON_EQUAL: return GL_EQUAL;
    case D3D11_COMPARISON_LESS_EQUAL: return GL_LEQUAL;
    case D3D11_COMPARISON_GREATER: return GL_GREATER;
    case D3D11_COMPARISON_NOT_EQUAL: return GL_NOTEQUAL;
    case D3D11_COMPARISON_GREATER_EQUAL: return GL_GEQUAL;
    default: return GL_ALWAYS;
    }
}
GLenum address(D3D11_TEXTURE_ADDRESS_MODE m) {
    return m == D3D11_TEXTURE_ADDRESS_WRAP ? GL_REPEAT : m == D3D11_TEXTURE_ADDRESS_MIRROR ? GL_MIRRORED_REPEAT : GL_CLAMP_TO_EDGE;
}

// the texture an SRV shows: an sRGB view of a linear texture reads its sRGB copy (made again when it changed)
GLuint srv_texture(ID3D11ShaderResourceView *v) {
    ID3D11Texture2D *t = v->tex;
    if (!t || !t->gl) return 0;
    if (!v->srgb || is_srgb(t->desc.Format)) return t->gl;
    if (!t->gl_srgb) {
        glGenTextures(1, &t->gl_srgb);
        glBindTexture(GL_TEXTURE_2D, t->gl_srgb);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_SRGB8_ALPHA8, t->desc.Width, t->desc.Height);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    if (t->srgb_gen != t->gen) {
        glCopyImageSubData(t->gl, GL_TEXTURE_2D, 0, 0, 0, 0, t->gl_srgb, GL_TEXTURE_2D, 0, 0, 0, 0, t->desc.Width,
                           t->desc.Height, 1);
        t->srgb_gen = t->gen;
    }
    return t->gl_srgb;
}

bool target_flipped() { return !(S.rtv && S.rtv->tex && S.rtv->tex->external); }
int target_height() {
    if (S.rtv && S.rtv->tex) return (int)S.rtv->tex->desc.Height;
    if (S.dsv && S.dsv->tex) return (int)S.dsv->tex->desc.Height;
    return 1;
}

void apply(GLenum &mode) {
    // render target
    GLuint color = S.rtv && S.rtv->tex ? S.rtv->tex->gl : 0, depth = S.dsv && S.dsv->tex ? S.dsv->tex->gl : 0;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_for(color, depth));
    if (S.rtv && S.rtv->tex) S.rtv->tex->gen++;
    const bool flip = target_flipped();
    const int H = target_height();
    int vy = flip ? (int)S.vp.TopLeftY : H - (int)(S.vp.TopLeftY + S.vp.Height);
    glViewport((int)S.vp.TopLeftX, vy, (int)S.vp.Width, (int)S.vp.Height);
    glDepthRangef(S.vp.MinDepth, S.vp.MaxDepth);
    glDisable(GL_SCISSOR_TEST);
    // blend (null: off, all channels written)
    const D3D11_RENDER_TARGET_BLEND_DESC *b = S.bs ? &S.bs->desc.RenderTarget[0] : nullptr;
    if (b && b->BlendEnable) {
        glEnable(GL_BLEND);
        glBlendFuncSeparate(blend_factor(b->SrcBlend), blend_factor(b->DestBlend), blend_factor(b->SrcBlendAlpha),
                            blend_factor(b->DestBlendAlpha));
        glBlendEquationSeparate(blend_op(b->BlendOp), blend_op(b->BlendOpAlpha));
        glBlendColor(S.factor[0], S.factor[1], S.factor[2], S.factor[3]);
    } else {
        glDisable(GL_BLEND);
    }
    UINT8 wm = b ? b->RenderTargetWriteMask : 15;
    glColorMask(wm & 1, (wm >> 1) & 1, (wm >> 2) & 1, (wm >> 3) & 1);
    // depth (null: on, written, less)
    if (!S.ds || S.ds->desc.DepthEnable) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(S.ds ? compare(S.ds->desc.DepthFunc) : GL_LESS);
        glDepthMask(!S.ds || S.ds->desc.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ALL);
    } else {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
    }
    glDisable(GL_STENCIL_TEST);
    // rasterizer (null: back faces culled, clockwise front)
    D3D11_CULL_MODE cull = S.rs ? S.rs->desc.CullMode : D3D11_CULL_BACK;
    bool ccw = S.rs && S.rs->desc.FrontCounterClockwise;
    if (cull == D3D11_CULL_NONE) {
        glDisable(GL_CULL_FACE);
    } else {
        glEnable(GL_CULL_FACE);
        glCullFace(cull == D3D11_CULL_FRONT ? GL_FRONT : GL_BACK);
        glFrontFace((ccw != flip) ? GL_CCW : GL_CW);  // (a flipped target turns the winding round)
    }
    // program
    Prog *p = program(S.vs, S.ps);
    glUseProgram(p ? p->prog : 0);
    if (p && p->yflip >= 0) glUniform1f(p->yflip, flip ? -1.0f : 1.0f);
    // constant buffers: binding N = register bN (the vertex shader's first: both stages use the same one there)
    for (int k = 0; k < 4; k++) {
        ID3D11Buffer *cb = S.vs_cb[k] ? S.vs_cb[k] : S.ps_cb[k];
        if (cb) glBindBufferBase(GL_UNIFORM_BUFFER, k, cb->gl);
    }
    // textures and samplers (a unit without its own sampler takes s0's; integer textures: none, they are fetched)
    for (int k = 0; k < 8; k++) {
        ID3D11ShaderResourceView *v = S.srv[k];
        glActiveTexture(GL_TEXTURE0 + k);
        if (!v || !v->tex) {
            glBindTexture(GL_TEXTURE_2D, 0);
            glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
            continue;
        }
        if (v->tex->array) {
            glBindTexture(GL_TEXTURE_2D, 0);
            glBindTexture(GL_TEXTURE_2D_ARRAY, v->tex->gl);
        } else {
            glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
            glBindTexture(GL_TEXTURE_2D, srv_texture(v));
        }
        ID3D11SamplerState *sm = S.smp[k] ? S.smp[k] : S.smp[0];
        bool integer = gl_format(v->tex->desc.Format).integer;
        glBindSampler(k, integer ? 0 : sm ? sm->gl : g_default_sampler);
    }
    glActiveTexture(GL_TEXTURE0);
    // vertex input
    glBindVertexArray(g_vao);
    static int enabled = 0;
    int n = S.layout ? S.layout->n : 0;
    if (S.vb && n) glBindBuffer(GL_ARRAY_BUFFER, S.vb->gl);
    for (int i = 0; i < n; i++) {
        const auto &e = S.layout->els[i];
        const void *off = (const void *)(uintptr_t)(S.vb_offset + e.offset);
        GLsizei st = (GLsizei)S.vb_stride;
        glEnableVertexAttribArray(e.loc);
        switch (e.fmt) {
        case DXGI_FORMAT_R32G32B32A32_FLOAT: glVertexAttribPointer(e.loc, 4, GL_FLOAT, GL_FALSE, st, off); break;
        case DXGI_FORMAT_R32G32B32_FLOAT: glVertexAttribPointer(e.loc, 3, GL_FLOAT, GL_FALSE, st, off); break;
        case DXGI_FORMAT_R32G32_FLOAT: glVertexAttribPointer(e.loc, 2, GL_FLOAT, GL_FALSE, st, off); break;
        case DXGI_FORMAT_R32_FLOAT: glVertexAttribPointer(e.loc, 1, GL_FLOAT, GL_FALSE, st, off); break;
        case DXGI_FORMAT_R8G8B8A8_UNORM: glVertexAttribPointer(e.loc, 4, GL_UNSIGNED_BYTE, GL_TRUE, st, off); break;
        case DXGI_FORMAT_R32G32B32A32_UINT: glVertexAttribIPointer(e.loc, 4, GL_UNSIGNED_INT, st, off); break;
        case DXGI_FORMAT_R32_UINT: glVertexAttribIPointer(e.loc, 1, GL_UNSIGNED_INT, st, off); break;
        case DXGI_FORMAT_R32_SINT: glVertexAttribIPointer(e.loc, 1, GL_INT, st, off); break;
        default: glDisableVertexAttribArray(e.loc); break;
        }
    }
    for (int i = n; i < enabled; i++) glDisableVertexAttribArray(i);
    enabled = n;
    mode = S.topo == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP ? GL_TRIANGLE_STRIP : GL_TRIANGLES;
}

void read_rows(ID3D11Texture2D *src, unsigned char *dst) {  // (D3D order: the top row first)
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_read_fbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, src->gl, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    const int w = src->desc.Width, h = src->desc.Height;
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, dst);
    if (src->external) {  // (GL order: turned)
        std::vector<unsigned char> row((size_t)w * 4);
        for (int y = 0; y < h / 2; y++) {
            unsigned char *a = dst + (size_t)y * w * 4, *b = dst + (size_t)(h - 1 - y) * w * 4;
            memcpy(row.data(), a, row.size()), memcpy(a, b, row.size()), memcpy(b, row.data(), row.size());
        }
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
}

}  // namespace

// ---------------------------------------------------------------- objects
ID3D11Buffer::~ID3D11Buffer() {
    if (gl) glDeleteBuffers(1, &gl);
    delete[] shadow;
}
ID3D11Texture2D::~ID3D11Texture2D() {
    if (gl) forget_texture(gl);
    if (gl && owns_gl) glDeleteTextures(1, &gl);
    if (gl_srgb) glDeleteTextures(1, &gl_srgb);
    delete[] cpu;
}
ID3D11VertexShader::~ID3D11VertexShader() { if (gl) glDeleteShader(gl); }
ID3D11PixelShader::~ID3D11PixelShader() { if (gl) glDeleteShader(gl); }
ID3D11SamplerState::~ID3D11SamplerState() { if (gl) glDeleteSamplers(1, &gl); }

namespace d3dgl {
bool init(ID3D11Device **dev, ID3D11DeviceContext **ctx) {
    glGenVertexArrays(1, &g_vao);
    glGenFramebuffers(1, &g_read_fbo);
    glGenFramebuffers(1, &g_draw_fbo);
    glGenSamplers(1, &g_default_sampler);
    glSamplerParameteri(g_default_sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(g_default_sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(g_default_sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(g_default_sampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    *dev = new ID3D11Device;
    *ctx = new ID3D11DeviceContext;
    psx::logf("d3dgl: %s / %s / %s", (const char *)glGetString(GL_VENDOR), (const char *)glGetString(GL_RENDERER),
              (const char *)glGetString(GL_VERSION));
    return true;
}
ID3D11Texture2D *wrap_texture(unsigned gl_tex, UINT w, UINT h, DXGI_FORMAT fmt, bool external) {
    ID3D11Texture2D *t = new ID3D11Texture2D;
    t->kind = 2;
    t->desc = {};
    t->desc.Width = w, t->desc.Height = h, t->desc.MipLevels = t->desc.ArraySize = 1;
    t->desc.Format = fmt;
    t->desc.SampleDesc.Count = 1;
    t->desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    t->gl = gl_tex;
    t->external = external;
    t->owns_gl = false;
    return t;
}
}  // namespace d3dgl

// ---------------------------------------------------------------- device
HRESULT ID3D11Device::CreateBuffer(const D3D11_BUFFER_DESC *d, const D3D11_SUBRESOURCE_DATA *init, ID3D11Buffer **out) {
    ID3D11Buffer *b = new ID3D11Buffer;
    b->kind = 1;
    b->desc = *d;
    glGenBuffers(1, &b->gl);
    GLenum target = (d->BindFlags & D3D11_BIND_CONSTANT_BUFFER) ? GL_UNIFORM_BUFFER
                    : (d->BindFlags & D3D11_BIND_INDEX_BUFFER) ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER;
    if (target == GL_ELEMENT_ARRAY_BUFFER) glBindVertexArray(g_vao);
    glBindBuffer(target, b->gl);
    glBufferData(target, d->ByteWidth, init ? init->pSysMem : nullptr,
                 d->Usage == D3D11_USAGE_DYNAMIC || target == GL_UNIFORM_BUFFER ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
    if (d->Usage == D3D11_USAGE_DYNAMIC) b->shadow = new unsigned char[d->ByteWidth];
    *out = b;
    return S_OK;
}

HRESULT ID3D11Device::CreateTexture2D(const D3D11_TEXTURE2D_DESC *d, const D3D11_SUBRESOURCE_DATA *init, ID3D11Texture2D **out) {
    ID3D11Texture2D *t = new ID3D11Texture2D;
    t->kind = 2;
    t->desc = *d;
    if (d->Usage == D3D11_USAGE_STAGING) {
        t->cpu = new unsigned char[(size_t)d->Width * d->Height * 4]();
        *out = t;
        return S_OK;
    }
    GlFmt f = gl_format(d->Format);
    int levels = d->MipLevels;
    if (levels == 0) {
        levels = 1;
        for (UINT s = std::max(d->Width, d->Height); s > 1; s >>= 1) levels++;
    }
    t->desc.MipLevels = levels;
    glGenTextures(1, &t->gl);
    if (d->ArraySize > 1) {  // (a texture array: the HD texture atlas; filtered with mip levels, clamped)
        t->array = true;
        glBindTexture(GL_TEXTURE_2D_ARRAY, t->gl);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, levels, f.internal, d->Width, d->Height, d->ArraySize);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, levels - 1);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        *out = t;
        return S_OK;
    }
    glBindTexture(GL_TEXTURE_2D, t->gl);
    glTexStorage2D(GL_TEXTURE_2D, levels, f.internal, d->Width, d->Height);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);
    GLenum filt = f.integer || d->Format == DXGI_FORMAT_D32_FLOAT ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (is_bgra(d->Format)) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
    }
    if (init && init->pSysMem) {
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, init->SysMemPitch ? init->SysMemPitch / f.bpp : 0);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, d->Width, d->Height, f.format, f.type, init->pSysMem);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    }
    *out = t;
    return S_OK;
}

HRESULT ID3D11Device::CreateShaderResourceView(ID3D11Resource *r, const D3D11_SHADER_RESOURCE_VIEW_DESC *d, ID3D11ShaderResourceView **out) {
    if (!r || r->kind != 2) return E_INVALIDARG;
    ID3D11ShaderResourceView *v = new ID3D11ShaderResourceView;
    v->tex = (ID3D11Texture2D *)r;
    v->tex->AddRef();
    v->srgb = d ? is_srgb(d->Format) : is_srgb(v->tex->desc.Format);
    *out = v;
    return S_OK;
}
HRESULT ID3D11Device::CreateRenderTargetView(ID3D11Resource *r, const D3D11_RENDER_TARGET_VIEW_DESC *d, ID3D11RenderTargetView **out) {
    if (!r || r->kind != 2) return E_INVALIDARG;
    ID3D11Texture2D *t = (ID3D11Texture2D *)r;
    if (d && is_srgb(d->Format) && t->desc.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS && t->owns_gl && t->gl) {
        // (an sRGB view to draw into a typeless texture: as GL has no such views, its store becomes sRGB - written
        // encoded, read decoded, as D3D does with its sRGB views)
        forget_texture(t->gl);
        glDeleteTextures(1, &t->gl);
        glGenTextures(1, &t->gl);
        glBindTexture(GL_TEXTURE_2D, t->gl);
        glTexStorage2D(GL_TEXTURE_2D, t->desc.MipLevels ? t->desc.MipLevels : 1, GL_SRGB8_ALPHA8, t->desc.Width, t->desc.Height);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        t->desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    }
    ID3D11RenderTargetView *v = new ID3D11RenderTargetView;
    v->tex = t;
    v->tex->AddRef();
    if (d) v->desc = *d;
    else v->desc.Format = v->tex->desc.Format, v->desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    *out = v;
    return S_OK;
}
HRESULT ID3D11Device::CreateDepthStencilView(ID3D11Resource *r, const D3D11_DEPTH_STENCIL_VIEW_DESC *, ID3D11DepthStencilView **out) {
    if (!r || r->kind != 2) return E_INVALIDARG;
    ID3D11DepthStencilView *v = new ID3D11DepthStencilView;
    v->tex = (ID3D11Texture2D *)r;
    v->tex->AddRef();
    *out = v;
    return S_OK;
}
HRESULT ID3D11Device::CreateVertexShader(const void *code, size_t, ID3D11ClassLinkage *, ID3D11VertexShader **out) {
    GLuint s = compile(GL_VERTEX_SHADER, (const char *)code);
    if (!s) return E_FAIL;
    ID3D11VertexShader *v = new ID3D11VertexShader;
    v->gl = s;
    *out = v;
    return S_OK;
}
HRESULT ID3D11Device::CreatePixelShader(const void *code, size_t, ID3D11ClassLinkage *, ID3D11PixelShader **out) {
    GLuint s = compile(GL_FRAGMENT_SHADER, (const char *)code);
    if (!s) return E_FAIL;
    ID3D11PixelShader *v = new ID3D11PixelShader;
    v->gl = s;
    *out = v;
    return S_OK;
}
HRESULT ID3D11Device::CreateInputLayout(const D3D11_INPUT_ELEMENT_DESC *el, UINT n, const void *, size_t, ID3D11InputLayout **out) {
    ID3D11InputLayout *l = new ID3D11InputLayout;
    l->n = (int)std::min<UINT>(n, 16);
    for (int i = 0; i < l->n; i++) l->els[i] = {i, el[i].Format, el[i].AlignedByteOffset};
    *out = l;
    return S_OK;
}
HRESULT ID3D11Device::CreateSamplerState(const D3D11_SAMPLER_DESC *d, ID3D11SamplerState **out) {
    ID3D11SamplerState *s = new ID3D11SamplerState;
    s->desc = *d;
    glGenSamplers(1, &s->gl);
    GLenum mn, mg;
    if (d->Filter == D3D11_FILTER_MIN_MAG_MIP_POINT) mn = GL_NEAREST_MIPMAP_NEAREST, mg = GL_NEAREST;
    else mn = GL_LINEAR_MIPMAP_LINEAR, mg = GL_LINEAR;
    glSamplerParameteri(s->gl, GL_TEXTURE_MIN_FILTER, mn);
    glSamplerParameteri(s->gl, GL_TEXTURE_MAG_FILTER, mg);
    glSamplerParameteri(s->gl, GL_TEXTURE_WRAP_S, address(d->AddressU));
    glSamplerParameteri(s->gl, GL_TEXTURE_WRAP_T, address(d->AddressV));
    glSamplerParameterf(s->gl, GL_TEXTURE_MIN_LOD, d->MinLOD);
    glSamplerParameterf(s->gl, GL_TEXTURE_MAX_LOD, std::min(d->MaxLOD, 1000.0f));
    if (d->Filter == D3D11_FILTER_ANISOTROPIC && d->MaxAnisotropy > 1)
        glSamplerParameterf(s->gl, GL_TEXTURE_MAX_ANISOTROPY_EXT, (float)d->MaxAnisotropy);
    glGetError();  // (anisotropy unsupported: ignored)
    *out = s;
    return S_OK;
}
HRESULT ID3D11Device::CreateRasterizerState(const D3D11_RASTERIZER_DESC *d, ID3D11RasterizerState **out) {
    ID3D11RasterizerState *s = new ID3D11RasterizerState;
    s->desc = *d;
    *out = s;
    return S_OK;
}
HRESULT ID3D11Device::CreateDepthStencilState(const D3D11_DEPTH_STENCIL_DESC *d, ID3D11DepthStencilState **out) {
    ID3D11DepthStencilState *s = new ID3D11DepthStencilState;
    s->desc = *d;
    *out = s;
    return S_OK;
}
HRESULT ID3D11Device::CreateBlendState(const D3D11_BLEND_DESC *d, ID3D11BlendState **out) {
    ID3D11BlendState *s = new ID3D11BlendState;
    s->desc = *d;
    *out = s;
    return S_OK;
}

// ---------------------------------------------------------------- context
void ID3D11DeviceContext::UpdateSubresource(ID3D11Resource *r, UINT sub, const D3D11_BOX *box, const void *data, UINT pitch, UINT) {
    if (!r || !data) return;
    if (r->kind == 1) {
        ID3D11Buffer *b = (ID3D11Buffer *)r;
        GLenum target = (b->desc.BindFlags & D3D11_BIND_CONSTANT_BUFFER) ? GL_UNIFORM_BUFFER : GL_ARRAY_BUFFER;
        glBindBuffer(target, b->gl);
        UINT off = box ? box->left : 0, len = box ? box->right - box->left : b->desc.ByteWidth;
        glBufferSubData(target, off, len, data);
        return;
    }
    ID3D11Texture2D *t = (ID3D11Texture2D *)r;
    if (!t->gl) return;
    GlFmt f = gl_format(t->desc.Format);
    UINT mips = t->desc.MipLevels ? t->desc.MipLevels : 1, mip = sub % mips, slice = sub / mips;
    UINT mw = std::max(1u, t->desc.Width >> mip), mh = std::max(1u, t->desc.Height >> mip);
    UINT x = box ? box->left : 0, y = box ? box->top : 0;
    UINT w = box ? box->right - box->left : mw, h = box ? box->bottom - box->top : mh;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, pitch ? pitch / f.bpp : 0);
    if (t->array) {
        glBindTexture(GL_TEXTURE_2D_ARRAY, t->gl);
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, mip, x, y, slice, w, h, 1, f.format, f.type, data);
    } else {
        glBindTexture(GL_TEXTURE_2D, t->gl);
        glTexSubImage2D(GL_TEXTURE_2D, mip, x, y, w, h, f.format, f.type, data);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    t->gen++;
}
HRESULT ID3D11DeviceContext::Map(ID3D11Resource *r, UINT, D3D11_MAP, UINT, D3D11_MAPPED_SUBRESOURCE *out) {
    if (!r) return E_FAIL;
    if (r->kind == 1) {
        ID3D11Buffer *b = (ID3D11Buffer *)r;
        if (!b->shadow) b->shadow = new unsigned char[b->desc.ByteWidth];
        out->pData = b->shadow, out->RowPitch = b->desc.ByteWidth, out->DepthPitch = 0;
        return S_OK;
    }
    ID3D11Texture2D *t = (ID3D11Texture2D *)r;
    if (!t->cpu) return E_FAIL;
    out->pData = t->cpu, out->RowPitch = t->desc.Width * 4, out->DepthPitch = 0;
    return S_OK;
}
void ID3D11DeviceContext::Unmap(ID3D11Resource *r, UINT) {
    if (!r || r->kind != 1) return;
    ID3D11Buffer *b = (ID3D11Buffer *)r;
    GLenum target = (b->desc.BindFlags & D3D11_BIND_CONSTANT_BUFFER) ? GL_UNIFORM_BUFFER : GL_ARRAY_BUFFER;
    glBindBuffer(target, b->gl);
    glBufferData(target, b->desc.ByteWidth, b->shadow, GL_DYNAMIC_DRAW);  // (a new store: the old one may be in use)
}
void ID3D11DeviceContext::CopyResource(ID3D11Resource *dst, ID3D11Resource *src) {
    if (!dst || !src || dst->kind != 2 || src->kind != 2) return;
    ID3D11Texture2D *d = (ID3D11Texture2D *)dst, *s = (ID3D11Texture2D *)src;
    if (d->cpu && s->gl) {
        read_rows(s, d->cpu);
        return;
    }
    if (!d->gl || !s->gl) return;
    const int w = std::min(d->desc.Width, s->desc.Width), h = std::min(d->desc.Height, s->desc.Height);
    if (d->external == s->external && gl_format(d->desc.Format).internal == gl_format(s->desc.Format).internal) {
        glCopyImageSubData(s->gl, GL_TEXTURE_2D, 0, 0, 0, 0, d->gl, GL_TEXTURE_2D, 0, 0, 0, 0, w, h, 1);
    } else {  // (rows turned between a swapchain image and a texture; formats converted)
        glBindFramebuffer(GL_READ_FRAMEBUFFER, g_read_fbo);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s->gl, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_draw_fbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, d->gl, 0);
        GLenum db = GL_COLOR_ATTACHMENT0;
        glDrawBuffers(1, &db);
        glDisable(GL_SCISSOR_TEST);
        glColorMask(1, 1, 1, 1);
        bool turn = d->external != s->external;
        glBlitFramebuffer(0, 0, w, h, 0, turn ? h : 0, w, turn ? 0 : h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    }
    d->gen++;
}
void ID3D11DeviceContext::GenerateMips(ID3D11ShaderResourceView *srv) {
    if (!srv || !srv->tex || !srv->tex->gl) return;
    glBindTexture(GL_TEXTURE_2D, srv->tex->gl);
    glGenerateMipmap(GL_TEXTURE_2D);
}
void ID3D11DeviceContext::ClearRenderTargetView(ID3D11RenderTargetView *rtv, const FLOAT color[4]) {
    if (!rtv || !rtv->tex || !rtv->tex->gl) return;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_for(rtv->tex->gl, 0));
    glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    glClearBufferfv(GL_COLOR, 0, color);
    rtv->tex->gen++;
}
void ID3D11DeviceContext::ClearDepthStencilView(ID3D11DepthStencilView *dsv, UINT flags, FLOAT depth, UINT8) {
    if (!dsv || !dsv->tex || !dsv->tex->gl || !(flags & D3D11_CLEAR_DEPTH)) return;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_for(0, dsv->tex->gl));
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glClearBufferfv(GL_DEPTH, 0, &depth);
}
void ID3D11DeviceContext::OMSetRenderTargets(UINT n, ID3D11RenderTargetView *const *rtvs, ID3D11DepthStencilView *dsv) {
    S.rtv = n && rtvs ? rtvs[0] : nullptr;
    S.dsv = dsv;
}
void ID3D11DeviceContext::OMSetBlendState(ID3D11BlendState *bs, const FLOAT factor[4], UINT) {
    S.bs = bs;
    for (int i = 0; i < 4; i++) S.factor[i] = factor ? factor[i] : 1.0f;
}
void ID3D11DeviceContext::OMSetDepthStencilState(ID3D11DepthStencilState *ds, UINT) { S.ds = ds; }
void ID3D11DeviceContext::RSSetViewports(UINT n, const D3D11_VIEWPORT *vp) { if (n && vp) S.vp = vp[0]; }
void ID3D11DeviceContext::RSSetState(ID3D11RasterizerState *rs) { S.rs = rs; }
void ID3D11DeviceContext::IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY t) { S.topo = t; }
void ID3D11DeviceContext::IASetInputLayout(ID3D11InputLayout *l) { S.layout = l; }
void ID3D11DeviceContext::IASetVertexBuffers(UINT slot, UINT n, ID3D11Buffer *const *b, const UINT *strides, const UINT *offsets) {
    if (slot != 0 || !n) return;
    S.vb = b ? b[0] : nullptr;
    S.vb_stride = strides ? strides[0] : 0;
    S.vb_offset = offsets ? offsets[0] : 0;
}
void ID3D11DeviceContext::IASetIndexBuffer(ID3D11Buffer *b, DXGI_FORMAT fmt, UINT offset) {
    S.ib = b, S.ib_fmt = fmt, S.ib_offset = offset;
}
void ID3D11DeviceContext::VSSetShader(ID3D11VertexShader *s, void *const *, UINT) { S.vs = s; }
void ID3D11DeviceContext::PSSetShader(ID3D11PixelShader *s, void *const *, UINT) { S.ps = s; }
void ID3D11DeviceContext::VSSetConstantBuffers(UINT slot, UINT n, ID3D11Buffer *const *b) {
    for (UINT i = 0; i < n && slot + i < 4; i++) S.vs_cb[slot + i] = b ? b[i] : nullptr;
}
void ID3D11DeviceContext::PSSetConstantBuffers(UINT slot, UINT n, ID3D11Buffer *const *b) {
    for (UINT i = 0; i < n && slot + i < 4; i++) S.ps_cb[slot + i] = b ? b[i] : nullptr;
}
void ID3D11DeviceContext::PSSetShaderResources(UINT slot, UINT n, ID3D11ShaderResourceView *const *v) {
    for (UINT i = 0; i < n && slot + i < 8; i++) S.srv[slot + i] = v ? v[i] : nullptr;
}
void ID3D11DeviceContext::PSSetSamplers(UINT slot, UINT n, ID3D11SamplerState *const *s) {
    for (UINT i = 0; i < n && slot + i < 8; i++) S.smp[slot + i] = s ? s[i] : nullptr;
}
void ID3D11DeviceContext::Draw(UINT count, UINT start) {
    GLenum mode;
    apply(mode);
    glDrawArrays(mode, start, count);
}
void ID3D11DeviceContext::DrawIndexed(UINT count, UINT start, INT base) {
    if (!S.ib) return;
    GLenum mode;
    apply(mode);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, S.ib->gl);
    bool u16 = S.ib_fmt == DXGI_FORMAT_R16_UINT;
    const void *off = (const void *)(uintptr_t)(S.ib_offset + start * (u16 ? 2 : 4));
    glDrawElementsBaseVertex(mode, count, u16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT, off, base);
}

namespace d3dgl {
void end_eye(ID3D11RenderTargetView *, ID3D11DepthStencilView *) {}  // (nothing discarded here)
}
