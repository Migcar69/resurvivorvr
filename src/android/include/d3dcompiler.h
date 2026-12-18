// Quest (Android) build: D3DCompile finds the GLSL ES translation of an HLSL source's entry point (shaders_gl.cpp);
// the "bytecode" handed to CreateVertexShader / CreatePixelShader is that GLSL text.
#pragma once
#include "d3d11.h"
#include <string>

struct ID3DBlob : D3DObject {
    std::string data;
    void *GetBufferPointer() { return (void *)data.c_str(); }
    size_t GetBufferSize() { return data.size() + 1; }
};
typedef ID3DBlob ID3D10Blob;
struct D3D_SHADER_MACRO { LPCSTR Name, Definition; };
struct ID3DInclude;
HRESULT D3DCompile(const void *src, size_t len, LPCSTR name, const D3D_SHADER_MACRO *defines, ID3DInclude *include,
                   LPCSTR entry, LPCSTR target, UINT flags1, UINT flags2, ID3DBlob **code, ID3DBlob **errors);
