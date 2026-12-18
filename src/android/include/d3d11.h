// Quest (Android) build: the part of Direct3D 11 the VR layer uses, implemented over OpenGL ES 3.2 (d3d11_gl.cpp).
// Same names, same calls: scene.cpp, vr_hands.cpp, vr_glove.cpp and vr_main.cpp compile unchanged. Shaders: the HLSL
// sources are matched to hand-written GLSL ES translations (shaders_gl.cpp).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

typedef int32_t HRESULT;
typedef uint32_t UINT;
typedef int32_t INT;
typedef int BOOL;
typedef float FLOAT;
typedef uint8_t UINT8;
typedef unsigned long ULONG;
typedef const char *LPCSTR;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define S_OK ((HRESULT)0)
#define E_FAIL ((HRESULT)0x80004005)
#define E_INVALIDARG ((HRESULT)0x80070057)
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#define FAILED(hr) (((HRESULT)(hr)) < 0)
#define D3D11_FLOAT32_MAX 3.402823466e+38f
#define D3D11_SDK_VERSION 7

enum DXGI_FORMAT {
    DXGI_FORMAT_UNKNOWN = 0,
    DXGI_FORMAT_R32G32B32A32_FLOAT = 2,
    DXGI_FORMAT_R32G32B32A32_UINT = 3,
    DXGI_FORMAT_R32G32B32_FLOAT = 6,
    DXGI_FORMAT_R32G32_FLOAT = 16,
    DXGI_FORMAT_R8G8B8A8_TYPELESS = 27,
    DXGI_FORMAT_R8G8B8A8_UNORM = 28,
    DXGI_FORMAT_R8G8B8A8_UNORM_SRGB = 29,
    DXGI_FORMAT_D32_FLOAT = 40,
    DXGI_FORMAT_R32_FLOAT = 41,
    DXGI_FORMAT_R32_UINT = 42,
    DXGI_FORMAT_R32_SINT = 43,
    DXGI_FORMAT_R16_UINT = 57,
    DXGI_FORMAT_B8G8R8A8_UNORM = 87,
    DXGI_FORMAT_B8G8R8A8_UNORM_SRGB = 91,
};
struct DXGI_SAMPLE_DESC { UINT Count = 1, Quality = 0; };

enum D3D11_USAGE { D3D11_USAGE_DEFAULT = 0, D3D11_USAGE_IMMUTABLE = 1, D3D11_USAGE_DYNAMIC = 2, D3D11_USAGE_STAGING = 3 };
enum D3D11_BIND_FLAG {
    D3D11_BIND_VERTEX_BUFFER = 0x1, D3D11_BIND_INDEX_BUFFER = 0x2, D3D11_BIND_CONSTANT_BUFFER = 0x4,
    D3D11_BIND_SHADER_RESOURCE = 0x8, D3D11_BIND_RENDER_TARGET = 0x20, D3D11_BIND_DEPTH_STENCIL = 0x40,
};
enum D3D11_CPU_ACCESS_FLAG { D3D11_CPU_ACCESS_WRITE = 0x10000, D3D11_CPU_ACCESS_READ = 0x20000 };
enum D3D11_RESOURCE_MISC_FLAG { D3D11_RESOURCE_MISC_GENERATE_MIPS = 0x1 };
enum D3D11_MAP { D3D11_MAP_READ = 1, D3D11_MAP_WRITE = 2, D3D11_MAP_READ_WRITE = 3, D3D11_MAP_WRITE_DISCARD = 4 };
enum D3D11_CLEAR_FLAG { D3D11_CLEAR_DEPTH = 0x1, D3D11_CLEAR_STENCIL = 0x2 };
enum D3D11_PRIMITIVE_TOPOLOGY { D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED = 0, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST = 4,
                                D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP = 5 };
enum D3D11_INPUT_CLASSIFICATION { D3D11_INPUT_PER_VERTEX_DATA = 0, D3D11_INPUT_PER_INSTANCE_DATA = 1 };
enum D3D11_FILL_MODE { D3D11_FILL_WIREFRAME = 2, D3D11_FILL_SOLID = 3 };
enum D3D11_CULL_MODE { D3D11_CULL_NONE = 1, D3D11_CULL_FRONT = 2, D3D11_CULL_BACK = 3 };
enum D3D11_COMPARISON_FUNC {
    D3D11_COMPARISON_NEVER = 1, D3D11_COMPARISON_LESS = 2, D3D11_COMPARISON_EQUAL = 3, D3D11_COMPARISON_LESS_EQUAL = 4,
    D3D11_COMPARISON_GREATER = 5, D3D11_COMPARISON_NOT_EQUAL = 6, D3D11_COMPARISON_GREATER_EQUAL = 7,
    D3D11_COMPARISON_ALWAYS = 8,
};
enum D3D11_DEPTH_WRITE_MASK { D3D11_DEPTH_WRITE_MASK_ZERO = 0, D3D11_DEPTH_WRITE_MASK_ALL = 1 };
enum D3D11_BLEND {
    D3D11_BLEND_ZERO = 1, D3D11_BLEND_ONE = 2, D3D11_BLEND_SRC_COLOR = 3, D3D11_BLEND_INV_SRC_COLOR = 4,
    D3D11_BLEND_SRC_ALPHA = 5, D3D11_BLEND_INV_SRC_ALPHA = 6, D3D11_BLEND_DEST_ALPHA = 7, D3D11_BLEND_INV_DEST_ALPHA = 8,
    D3D11_BLEND_DEST_COLOR = 9, D3D11_BLEND_INV_DEST_COLOR = 10, D3D11_BLEND_BLEND_FACTOR = 14,
    D3D11_BLEND_INV_BLEND_FACTOR = 15,
};
enum D3D11_BLEND_OP { D3D11_BLEND_OP_ADD = 1, D3D11_BLEND_OP_SUBTRACT = 2, D3D11_BLEND_OP_REV_SUBTRACT = 3,
                      D3D11_BLEND_OP_MIN = 4, D3D11_BLEND_OP_MAX = 5 };
enum D3D11_COLOR_WRITE_ENABLE { D3D11_COLOR_WRITE_ENABLE_ALL = 15 };
enum D3D11_FILTER { D3D11_FILTER_MIN_MAG_MIP_POINT = 0, D3D11_FILTER_MIN_MAG_MIP_LINEAR = 0x15,
                    D3D11_FILTER_ANISOTROPIC = 0x55 };
enum D3D11_TEXTURE_ADDRESS_MODE { D3D11_TEXTURE_ADDRESS_WRAP = 1, D3D11_TEXTURE_ADDRESS_MIRROR = 2,
                                  D3D11_TEXTURE_ADDRESS_CLAMP = 3 };
enum D3D11_RTV_DIMENSION { D3D11_RTV_DIMENSION_UNKNOWN = 0, D3D11_RTV_DIMENSION_TEXTURE2D = 4 };
enum D3D11_SRV_DIMENSION { D3D11_SRV_DIMENSION_UNKNOWN = 0, D3D11_SRV_DIMENSION_TEXTURE2D = 4, D3D11_SRV_DIMENSION_TEXTURE2DARRAY = 5 };
inline UINT D3D11CalcSubresource(UINT mip, UINT slice, UINT mips) { return mip + slice * mips; }
enum D3D11_DSV_DIMENSION { D3D11_DSV_DIMENSION_UNKNOWN = 0, D3D11_DSV_DIMENSION_TEXTURE2D = 3 };
enum D3D_FEATURE_LEVEL { D3D_FEATURE_LEVEL_11_0 = 0xb000 };
enum D3D_DRIVER_TYPE { D3D_DRIVER_TYPE_UNKNOWN = 0, D3D_DRIVER_TYPE_HARDWARE = 1 };

struct D3D11_BUFFER_DESC { UINT ByteWidth; D3D11_USAGE Usage; UINT BindFlags; UINT CPUAccessFlags; UINT MiscFlags;
                           UINT StructureByteStride; };
struct D3D11_TEXTURE2D_DESC { UINT Width, Height, MipLevels, ArraySize; DXGI_FORMAT Format; DXGI_SAMPLE_DESC SampleDesc;
                              D3D11_USAGE Usage; UINT BindFlags, CPUAccessFlags, MiscFlags; };
struct D3D11_SUBRESOURCE_DATA { const void *pSysMem; UINT SysMemPitch; UINT SysMemSlicePitch; };
struct D3D11_MAPPED_SUBRESOURCE { void *pData; UINT RowPitch; UINT DepthPitch; };
struct D3D11_BOX { UINT left, top, front, right, bottom, back; };
struct D3D11_VIEWPORT { FLOAT TopLeftX, TopLeftY, Width, Height, MinDepth, MaxDepth; };
struct D3D11_INPUT_ELEMENT_DESC { LPCSTR SemanticName; UINT SemanticIndex; DXGI_FORMAT Format; UINT InputSlot;
                                  UINT AlignedByteOffset; D3D11_INPUT_CLASSIFICATION InputSlotClass;
                                  UINT InstanceDataStepRate; };
struct D3D11_RASTERIZER_DESC { D3D11_FILL_MODE FillMode; D3D11_CULL_MODE CullMode; BOOL FrontCounterClockwise;
                               INT DepthBias; FLOAT DepthBiasClamp, SlopeScaledDepthBias; BOOL DepthClipEnable,
                               ScissorEnable, MultisampleEnable, AntialiasedLineEnable; };
struct D3D11_DEPTH_STENCILOP_DESC { int StencilFailOp, StencilDepthFailOp, StencilPassOp, StencilFunc; };
struct D3D11_DEPTH_STENCIL_DESC { BOOL DepthEnable; D3D11_DEPTH_WRITE_MASK DepthWriteMask;
                                  D3D11_COMPARISON_FUNC DepthFunc; BOOL StencilEnable; UINT8 StencilReadMask,
                                  StencilWriteMask; D3D11_DEPTH_STENCILOP_DESC FrontFace, BackFace; };
struct D3D11_RENDER_TARGET_BLEND_DESC { BOOL BlendEnable; D3D11_BLEND SrcBlend, DestBlend; D3D11_BLEND_OP BlendOp;
                                        D3D11_BLEND SrcBlendAlpha, DestBlendAlpha; D3D11_BLEND_OP BlendOpAlpha;
                                        UINT8 RenderTargetWriteMask; };
struct D3D11_BLEND_DESC { BOOL AlphaToCoverageEnable, IndependentBlendEnable; D3D11_RENDER_TARGET_BLEND_DESC RenderTarget[8]; };
struct D3D11_SAMPLER_DESC { D3D11_FILTER Filter; D3D11_TEXTURE_ADDRESS_MODE AddressU, AddressV, AddressW; FLOAT MipLODBias;
                            UINT MaxAnisotropy; D3D11_COMPARISON_FUNC ComparisonFunc; FLOAT BorderColor[4]; FLOAT MinLOD,
                            MaxLOD; };
struct D3D11_TEX2D_SRV { UINT MostDetailedMip, MipLevels; };
struct D3D11_SHADER_RESOURCE_VIEW_DESC { DXGI_FORMAT Format; D3D11_SRV_DIMENSION ViewDimension;
                                         union { D3D11_TEX2D_SRV Texture2D; }; };
struct D3D11_TEX2D_RTV { UINT MipSlice; };
struct D3D11_RENDER_TARGET_VIEW_DESC { DXGI_FORMAT Format; D3D11_RTV_DIMENSION ViewDimension;
                                       union { D3D11_TEX2D_RTV Texture2D; }; };
struct D3D11_DEPTH_STENCIL_VIEW_DESC { DXGI_FORMAT Format; D3D11_DSV_DIMENSION ViewDimension; UINT Flags; };

// ---- objects (reference counted as COM objects; GL names inside)
struct D3DObject {
    ULONG refs = 1;
    virtual ~D3DObject() {}
    ULONG AddRef() { return ++refs; }
    ULONG Release() {
        ULONG r = --refs;
        if (!r) delete this;
        return r;
    }
};
#define __uuidof(x) 0
struct ID3D11Resource : D3DObject {
    int kind = 0;  // 1 buffer, 2 texture
    HRESULT QueryInterface(int, void **out) {  // (to ID3D11Texture2D: the only use)
        if (kind != 2) return E_FAIL;
        AddRef();
        *out = this;
        return S_OK;
    }
};
struct ID3D11Buffer : ID3D11Resource {
    D3D11_BUFFER_DESC desc{};
    unsigned gl = 0;
    unsigned char *shadow = nullptr;  // (constant buffers: the CPU copy Map writes into)
    bool gl_mapped = false;           // (vertex buffers: mapped straight from GL)
    ~ID3D11Buffer() override;
};
struct ID3D11Texture2D : ID3D11Resource {
    D3D11_TEXTURE2D_DESC desc{};
    unsigned gl = 0;               // GL texture (0: a staging texture, CPU memory only)
    unsigned gl_srgb = 0;          // (a TYPELESS texture also viewed as sRGB: a copy in an sRGB format)
    unsigned long long gen = 0, srgb_gen = ~0ull;  // rendered / updated count; the sRGB copy's
    unsigned char *cpu = nullptr;  // staging: its pixels (rows of Width * 4 bytes)
    bool external = false;         // an OpenXR swapchain image (GL convention: bottom row first)
    bool owns_gl = true;
    bool array = false;            // ArraySize > 1: a GL_TEXTURE_2D_ARRAY (the HD texture atlas)
    bool pend_color = false, pend_depth = false;  // a clear asked for, done with the next draw into it (tiled GPU)
    float clear_color[4] = {}, clear_depth = 1;
    ~ID3D11Texture2D() override;
    void GetDesc(D3D11_TEXTURE2D_DESC *d) const { *d = desc; }
};
struct ID3D11ShaderResourceView : D3DObject {
    ID3D11Texture2D *tex = nullptr;
    bool srgb = false;
    ~ID3D11ShaderResourceView() override { if (tex) tex->Release(); }
    void GetResource(ID3D11Resource **r) { tex->AddRef(); *r = tex; }
};
struct ID3D11RenderTargetView : D3DObject {
    ID3D11Texture2D *tex = nullptr;
    D3D11_RENDER_TARGET_VIEW_DESC desc{};
    void GetDesc(D3D11_RENDER_TARGET_VIEW_DESC *d) const { *d = desc; }
    ~ID3D11RenderTargetView() override { if (tex) tex->Release(); }
    void GetResource(ID3D11Resource **r) { tex->AddRef(); *r = tex; }
};
struct ID3D11DepthStencilView : D3DObject {
    ID3D11Texture2D *tex = nullptr;
    ~ID3D11DepthStencilView() override { if (tex) tex->Release(); }
};
struct ID3D11VertexShader : D3DObject { unsigned gl = 0; int id = 0; ~ID3D11VertexShader() override; };
struct ID3D11PixelShader : D3DObject { unsigned gl = 0; int id = 0; ~ID3D11PixelShader() override; };
struct ID3D11InputLayout : D3DObject {
    struct El { int loc; DXGI_FORMAT fmt; UINT offset; };
    El els[16];
    int n = 0;
};
struct ID3D11SamplerState : D3DObject { D3D11_SAMPLER_DESC desc{}; unsigned gl = 0, gl_skip = 0; ~ID3D11SamplerState() override; };
struct ID3D11RasterizerState : D3DObject { D3D11_RASTERIZER_DESC desc{}; };
struct ID3D11DepthStencilState : D3DObject { D3D11_DEPTH_STENCIL_DESC desc{}; };
struct ID3D11BlendState : D3DObject { D3D11_BLEND_DESC desc{}; };
struct ID3D11ClassLinkage;
struct ID3D11Query;

struct ID3D11Device : D3DObject {
    HRESULT CreateBuffer(const D3D11_BUFFER_DESC *d, const D3D11_SUBRESOURCE_DATA *init, ID3D11Buffer **out);
    HRESULT CreateTexture2D(const D3D11_TEXTURE2D_DESC *d, const D3D11_SUBRESOURCE_DATA *init, ID3D11Texture2D **out);
    HRESULT CreateShaderResourceView(ID3D11Resource *r, const D3D11_SHADER_RESOURCE_VIEW_DESC *d, ID3D11ShaderResourceView **out);
    HRESULT CreateRenderTargetView(ID3D11Resource *r, const D3D11_RENDER_TARGET_VIEW_DESC *d, ID3D11RenderTargetView **out);
    HRESULT CreateDepthStencilView(ID3D11Resource *r, const D3D11_DEPTH_STENCIL_VIEW_DESC *d, ID3D11DepthStencilView **out);
    HRESULT CreateVertexShader(const void *code, size_t len, ID3D11ClassLinkage *, ID3D11VertexShader **out);
    HRESULT CreatePixelShader(const void *code, size_t len, ID3D11ClassLinkage *, ID3D11PixelShader **out);
    HRESULT CreateInputLayout(const D3D11_INPUT_ELEMENT_DESC *el, UINT n, const void *code, size_t len, ID3D11InputLayout **out);
    HRESULT CreateSamplerState(const D3D11_SAMPLER_DESC *d, ID3D11SamplerState **out);
    HRESULT CreateRasterizerState(const D3D11_RASTERIZER_DESC *d, ID3D11RasterizerState **out);
    HRESULT CreateDepthStencilState(const D3D11_DEPTH_STENCIL_DESC *d, ID3D11DepthStencilState **out);
    HRESULT CreateBlendState(const D3D11_BLEND_DESC *d, ID3D11BlendState **out);
};

struct ID3D11DeviceContext : D3DObject {
    void UpdateSubresource(ID3D11Resource *r, UINT sub, const D3D11_BOX *box, const void *data, UINT row_pitch, UINT depth_pitch);
    HRESULT Map(ID3D11Resource *r, UINT sub, D3D11_MAP type, UINT flags, D3D11_MAPPED_SUBRESOURCE *out);
    void Unmap(ID3D11Resource *r, UINT sub);
    void CopyResource(ID3D11Resource *dst, ID3D11Resource *src);
    void GenerateMips(ID3D11ShaderResourceView *srv);
    void ClearRenderTargetView(ID3D11RenderTargetView *rtv, const FLOAT color[4]);
    void ClearDepthStencilView(ID3D11DepthStencilView *dsv, UINT flags, FLOAT depth, UINT8 stencil);
    void OMSetRenderTargets(UINT n, ID3D11RenderTargetView *const *rtvs, ID3D11DepthStencilView *dsv);
    void OMSetBlendState(ID3D11BlendState *bs, const FLOAT factor[4], UINT mask);
    void OMSetDepthStencilState(ID3D11DepthStencilState *ds, UINT ref);
    void RSSetViewports(UINT n, const D3D11_VIEWPORT *vp);
    void RSSetState(ID3D11RasterizerState *rs);
    void IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY t);
    void IASetInputLayout(ID3D11InputLayout *l);
    void IASetVertexBuffers(UINT slot, UINT n, ID3D11Buffer *const *b, const UINT *strides, const UINT *offsets);
    void IASetIndexBuffer(ID3D11Buffer *b, DXGI_FORMAT fmt, UINT offset);
    void VSSetShader(ID3D11VertexShader *s, void *const *, UINT);
    void PSSetShader(ID3D11PixelShader *s, void *const *, UINT);
    void VSSetConstantBuffers(UINT slot, UINT n, ID3D11Buffer *const *b);
    void PSSetConstantBuffers(UINT slot, UINT n, ID3D11Buffer *const *b);
    void PSSetShaderResources(UINT slot, UINT n, ID3D11ShaderResourceView *const *v);
    void PSSetSamplers(UINT slot, UINT n, ID3D11SamplerState *const *s);
    void Draw(UINT count, UINT start);
    void DrawIndexed(UINT count, UINT start, INT base);
    void Flush() {}
};

// The Quest frontend: the GL context's device and context, and the OpenXR swapchain images wrapped as textures.
namespace d3dgl {
bool init(ID3D11Device **dev, ID3D11DeviceContext **ctx);
ID3D11Texture2D *wrap_texture(unsigned gl_tex, UINT w, UINT h, DXGI_FORMAT fmt, bool external);
// an eye's picture done (before its swapchain image is released): pending clears done, the depth thrown away
void end_eye(ID3D11RenderTargetView *rtv, ID3D11DepthStencilView *dsv);
}
