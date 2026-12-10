// Texture packs in the Beetle PSX HW format (<content>-texture-replacements/<texture crc>-<palette crc>.png):
// replacement pictures for the game's own textures, drawn by the scene renderer in their place.
//
// The texture key is the CRC32 of a CPU -> VRAM upload as it arrived (psx::TexUpload, tracked by the GPU core and
// kept in save states); the palette key the CRC32 of the 16 / 256 CLUT entries a primitive draws with (0 for 15-bit
// textures). A picture covers its whole upload, scaled (texels of the upload x scale; packs use 4x).
#pragma once
#include <d3d11.h>

#include <cstdint>
#include <string>

namespace texpack {

// Finds the pack: the folder HDtextures next to the program (or in the current folder; development builds: up to two
// folders above the program), its pictures in it or in a folder inside it, and indexes them. false: no pack.
bool init(ID3D11Device *dev, ID3D11DeviceContext *ctx);
bool available();
const std::string &folder();
void set_enabled(bool on);
bool enabled();

// Where a picture is in the atlas (level 0 pixels), ready to sample
struct Placed {
    uint16_t x, y;   // top-left in the slice
    uint16_t w, h;   // picture size
    uint8_t slice;
    float scale;     // picture pixels per texel of the upload
};
// Picture for that texture / palette key: true and its place when it is in the atlas; else false (unknown key, or
// still loading - asked for, it arrives in a later frame).
bool lookup(uint32_t tex_crc, uint32_t pal_crc, int upload_texels_w, Placed &out);
bool has(uint32_t tex_crc, uint32_t pal_crc);
// Once a frame on the rendering thread: puts the pictures decoded since into the atlas.
void pump();
ID3D11ShaderResourceView *atlas_srv();
ID3D11SamplerState *sampler();
constexpr int ATLAS = 2048, MIPS = 6, SLICES = 12;

// CRC32 (zlib)
uint32_t crc32(uint32_t crc, const void *data, size_t n);

}  // namespace texpack
