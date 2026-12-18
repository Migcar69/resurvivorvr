// Texture packs (see texpack.h): the index of the pack's pictures, their decoding on worker threads (WIC), and an
// atlas texture array that holds the ones in use, with their mip levels.
#include "texpack.h"

#include <windows.h>
#ifdef __ANDROID__  // (Quest: the pictures decoded with stb_image, the folders read with POSIX calls)
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#define STBI_ONLY_PNG
#define STBI_NO_STDIO_FAILURE_STRINGS
#define STB_IMAGE_IMPLEMENTATION
#include "../../third_party/stb/stb_image.h"
#else
#include <wincodec.h>
#endif

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#ifndef __ANDROID__
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#endif

namespace psx { void logf(const char *fmt, ...); }

namespace texpack {

namespace {

ID3D11Device *dev;
ID3D11DeviceContext *ctx;
ID3D11Texture2D *atlas_tex;
ID3D11ShaderResourceView *srv;
ID3D11SamplerState *samp;
std::string pack_dir;
bool on = true;
const wchar_t *FOLDER = L"HDtextures";

uint64_t key_of(uint32_t t, uint32_t p) { return ((uint64_t)t << 32) | p; }
std::unordered_map<uint64_t, std::wstring> files;  // key -> picture path

// A decoded picture: premultiplied RGBA, its mip levels one after the other
struct Decoded {
    uint64_t key;
    int w = 0, h = 0;
    std::vector<std::vector<uint8_t>> levels;
};

struct Entry {
    int state = 0;  // 0 not loaded, 1 asked, 2 in the atlas, 3 failed
    Placed at{};
    uint64_t used = 0;
};
std::unordered_map<uint64_t, Entry> entries;
uint64_t frame_no = 0;

// Shelves of each slice (32-texel cells, so every mip level down to 1/32 keeps whole cells apart)
struct Slice { int x = 0, y = 0, row_h = 0; };
Slice slices[SLICES];

std::mutex qm;
std::condition_variable qcv;
std::deque<uint64_t> todo;
std::vector<Decoded> done;
std::vector<std::thread> workers;
std::atomic<bool> quit{false};

#ifdef __ANDROID__
typedef void IWICImagingFactory;
std::string narrow(const std::wstring &w);
bool decode(IWICImagingFactory *, const std::wstring &path, Decoded &d) {
    int iw = 0, ih = 0, comp = 0;
    stbi_uc *data = stbi_load(narrow(path).c_str(), &iw, &ih, &comp, 4);
    if (!data || iw <= 0 || ih <= 0) { if (data) stbi_image_free(data); return false; }
    UINT w = (UINT)iw, h = (UINT)ih;
    std::vector<uint8_t> px(data, data + (size_t)w * h * 4);
    stbi_image_free(data);
#else
bool decode(IWICImagingFactory *wic, const std::wstring &path, Decoded &d) {
    IWICBitmapDecoder *dec = nullptr;
    IWICBitmapFrameDecode *frame = nullptr;
    IWICFormatConverter *conv = nullptr;
    bool ok = false;
    UINT w = 0, h = 0;
    std::vector<uint8_t> px;
    if (SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                 &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h &&
        SUCCEEDED(wic->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom))) {
        px.resize((size_t)w * h * 4);
        ok = SUCCEEDED(conv->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data()));
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    if (!ok) return false;
#endif
    // premultiplied alpha: filtering never brings the colour of transparent texels (black) into the edges
    for (size_t i = 0; i < px.size(); i += 4) {
        unsigned a = px[i + 3];
        for (int c = 0; c < 3; c++) px[i + c] = (uint8_t)((px[i + c] * a + 127) / 255);
    }
    auto half = [](const std::vector<uint8_t> &s, int sw, int sh, int &dw, int &dh) {
        dw = std::max(1, (sw + 1) / 2), dh = std::max(1, (sh + 1) / 2);
        std::vector<uint8_t> o((size_t)dw * dh * 4);
        for (int y = 0; y < dh; y++)
            for (int x = 0; x < dw; x++)
                for (int c = 0; c < 4; c++) {
                    int x0 = std::min(2 * x, sw - 1), x1 = std::min(2 * x + 1, sw - 1);
                    int y0 = std::min(2 * y, sh - 1), y1 = std::min(2 * y + 1, sh - 1);
                    int sum = s[((size_t)y0 * sw + x0) * 4 + c] + s[((size_t)y0 * sw + x1) * 4 + c] +
                              s[((size_t)y1 * sw + x0) * 4 + c] + s[((size_t)y1 * sw + x1) * 4 + c];
                    o[((size_t)y * dw + x) * 4 + c] = (uint8_t)((sum + 2) / 4);
                }
        return o;
    };
    int cw = (int)w, ch = (int)h;
    while (cw > ATLAS || ch > ATLAS) {  // too big for a slice: halved (its scale follows from the size)
        int nw, nh;
        px = half(px, cw, ch, nw, nh);
        cw = nw, ch = nh;
    }
    d.w = cw, d.h = ch;
    d.levels.push_back(std::move(px));
    for (int k = 1; k < MIPS; k++) {
        int nw, nh;
        d.levels.push_back(half(d.levels.back(), cw, ch, nw, nh));
        cw = nw, ch = nh;
    }
    return true;
}

void worker() {
#ifdef __ANDROID__
    int wic_dummy = 0;
    IWICImagingFactory *wic = &wic_dummy;
#else
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory *wic = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
#endif
    for (;;) {
        uint64_t key;
        std::wstring path;
        {
            std::unique_lock<std::mutex> lk(qm);
            qcv.wait(lk, [] { return quit || !todo.empty(); });
            if (quit) break;
            key = todo.front();
            todo.pop_front();
            path = files.find(key)->second;
        }
        Decoded d;
        d.key = key;
        if (!wic || !decode(wic, path, d)) d.w = 0;
        std::lock_guard<std::mutex> lk(qm);
        done.push_back(std::move(d));
    }
#ifndef __ANDROID__
    if (wic) wic->Release();
    CoUninitialize();
#endif
}

#ifdef __ANDROID__
std::string narrow(const std::wstring &w) {
    std::string s;
    for (wchar_t c : w) s += (char)c;  // (the pack's names are ASCII)
    return s;
}
std::wstring widen(const std::string &s) { return std::wstring(s.begin(), s.end()); }
bool ends_png(const char *n) {
    size_t l = strlen(n);
    return l > 4 && strcasecmp(n + l - 4, ".png") == 0;
}
bool has_png(const std::wstring &dir) {
    DIR *d = opendir(narrow(dir).c_str());
    if (!d) return false;
    bool any = false;
    while (dirent *e = readdir(d))
        if (ends_png(e->d_name)) { any = true; break; }
    closedir(d);
    return any;
}
bool find_pictures(const std::wstring &dir, int depth, std::wstring &out) {
    if (has_png(dir)) { out = dir; return true; }
    if (depth <= 0) return false;
    DIR *d = opendir(narrow(dir).c_str());
    if (!d) return false;
    std::vector<std::wstring> subs;
    while (dirent *e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        std::string p = narrow(dir) + "/" + e->d_name;
        struct stat st;
        if (stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) subs.push_back(widen(e->d_name));
    }
    closedir(d);
    for (auto &s : subs)
        if (find_pictures(dir + L"/" + s, depth - 1, out)) return true;
    return false;
}
void index_pack(const std::wstring &dir) {
    DIR *d = opendir(narrow(dir).c_str());
    if (!d) return;
    std::vector<std::pair<uint32_t, std::wstring>> bare;
    while (dirent *e = readdir(d)) {
        if (!ends_png(e->d_name)) continue;
        unsigned t = 0, p = 0;
        int n = 0;
        std::wstring path = dir + L"/" + widen(e->d_name);
        if (sscanf(e->d_name, "%x-%x.%n", &t, &p, &n) == 2 && n > 0) files[key_of(t, p)] = path;
        else if (sscanf(e->d_name, "%x.%n", &t, &n) == 1 && n > 0) bare.push_back({t, path});
    }
    closedir(d);
    for (auto &b : bare)
        if (!files.count(key_of(b.first, 0))) files[key_of(b.first, 0)] = b.second;
}
#else
bool has_png(const std::wstring &dir) {
    WIN32_FIND_DATAW pf;
    HANDLE ph = FindFirstFileW((dir + L"\\*.png").c_str(), &pf);
    if (ph == INVALID_HANDLE_VALUE) return false;
    FindClose(ph);
    return true;
}

// the first folder with pictures in it: dir itself, or one below it (at most depth levels down) - the pack's own folder
// as it comes out of its archive works too
bool find_pictures(const std::wstring &dir, int depth, std::wstring &out) {
    if (has_png(dir)) { out = dir; return true; }
    if (depth <= 0) return false;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::vector<std::wstring> subs;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.') subs.push_back(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (auto &s : subs)
        if (find_pictures(dir + L"\\" + s, depth - 1, out)) return true;
    return false;
}

std::string narrow(const std::wstring &w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
}

void index_pack(const std::wstring &dir) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*.png").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::pair<uint32_t, std::wstring>> bare;
    do {
        unsigned t = 0, p = 0;
        int n = 0;
        if (swscanf(fd.cFileName, L"%x-%x.%n", &t, &p, &n) == 2 && n > 0) files[key_of(t, p)] = dir + L"\\" + fd.cFileName;
        else if (swscanf(fd.cFileName, L"%x.%n", &t, &n) == 1 && n > 0) bare.push_back({t, dir + L"\\" + fd.cFileName});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    // "<crc>.png": a 15-bit texture (no palette) from older dumps, as "<crc>-0.png"
    for (auto &b : bare)
        if (!files.count(key_of(b.first, 0))) files[key_of(b.first, 0)] = b.second;
}

#endif

// a place for a w x h picture; frees the slice used longest ago when the atlas is full
bool place(int w, int h, Placed &at) {
    int cw = (w + 31) & ~31, ch = (h + 31) & ~31;
    for (int pass = 0; pass < 2; pass++) {
        for (int s = 0; s < SLICES; s++) {
            Slice &sl = slices[s];
            if (sl.x + cw > ATLAS) sl.x = 0, sl.y += sl.row_h, sl.row_h = 0;
            if (sl.y + ch > ATLAS) continue;
            at.x = (uint16_t)sl.x, at.y = (uint16_t)sl.y, at.slice = (uint8_t)s;
            sl.x += cw;
            sl.row_h = std::max(sl.row_h, ch);
            return true;
        }
        if (pass) break;
        // full: empty the slice whose newest use is the oldest (not one drawn this frame)
        uint64_t newest[SLICES] = {};
        for (auto &e : entries)
            if (e.second.state == 2) newest[e.second.at.slice] = std::max(newest[e.second.at.slice], e.second.used);
        int victim = -1;
        for (int s = 0; s < SLICES; s++)
            if (newest[s] < frame_no && (victim < 0 || newest[s] < newest[victim])) victim = s;
        if (victim < 0) return false;
        for (auto &e : entries)
            if (e.second.state == 2 && e.second.at.slice == victim) e.second.state = 0;
        slices[victim] = Slice();
    }
    return false;
}

}  // namespace

uint32_t crc32(uint32_t crc, const void *data, size_t n) {
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    const uint8_t *b = (const uint8_t *)data;
    crc = ~crc;
    for (size_t i = 0; i < n; i++) crc = table[(crc ^ b[i]) & 0xff] ^ (crc >> 8);
    return ~crc;
}

bool init(ID3D11Device *d, ID3D11DeviceContext *c) {
    dev = d, ctx = c;
    if (const char *off = getenv("PSXVR_NOTEXPACK")) { (void)off; return false; }
    std::wstring found;
#ifdef __ANDROID__
    bool ok = find_pictures(widen(std::string(".")) + L"/" + FOLDER, 2, found);  // (in the app's files folder)
#else
    wchar_t exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring exe_dir(exe, n);
    exe_dir = exe_dir.substr(0, exe_dir.find_last_of(L"\\/"));
    wchar_t cwd[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH, cwd);
    // the HDtextures folder next to the program, in the current folder, or (development builds) up to two folders above
    // the program
    std::wstring up1 = exe_dir.substr(0, exe_dir.find_last_of(L"\\/")), up2 = up1.substr(0, up1.find_last_of(L"\\/"));
    bool ok = false;
    for (const std::wstring &base : {exe_dir, std::wstring(cwd), up1, up2})
        if (!ok) ok = find_pictures(base + L"\\" + FOLDER, 2, found);
#endif
    if (!ok) return false;
    index_pack(found);
    if (files.empty()) return false;
    pack_dir = narrow(found);
    psx::logf("texture pack: %s (%zu pictures)", pack_dir.c_str(), files.size());

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = td.Height = ATLAS;
    td.MipLevels = MIPS;
    td.ArraySize = SLICES;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &atlas_tex)) ||
        FAILED(dev->CreateShaderResourceView(atlas_tex, nullptr, &srv))) {
        files.clear();
        return false;
    }
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_ANISOTROPIC;
    sd.MaxAnisotropy = 8;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = (float)(MIPS - 1);
    dev->CreateSamplerState(&sd, &samp);
    for (int i = 0; i < 3; i++) workers.emplace_back(worker);
    for (auto &w : workers) w.detach();  // (they live as long as the program)
    return true;
}

bool available() { return !files.empty(); }
const std::string &folder() { return pack_dir; }
void set_enabled(bool e) { on = e; }
bool enabled() { return on && available(); }
ID3D11ShaderResourceView *atlas_srv() { return srv; }
ID3D11SamplerState *sampler() { return samp; }

bool has(uint32_t t, uint32_t p) { return files.count(key_of(t, p)) != 0; }

bool lookup(uint32_t t, uint32_t p, int upload_texels_w, Placed &out) {
    if (!enabled()) return false;
    uint64_t k = key_of(t, p);
    auto f = files.find(k);
    if (f == files.end()) return false;
    Entry &e = entries[k];
    e.used = frame_no;
    if (e.state == 0) {
        e.state = 1;
        std::lock_guard<std::mutex> lk(qm);
        todo.push_back(k);
        qcv.notify_one();
        return false;
    }
    if (e.state != 2) return false;
    out = e.at;
    out.scale = (float)e.at.w / (float)std::max(1, upload_texels_w);
    return true;
}

void pump() {
    frame_no++;
    if (!available()) return;
    std::vector<Decoded> got;
    {
        std::lock_guard<std::mutex> lk(qm);
        // at most a few pictures a frame (no hitch when a room's textures arrive together)
        size_t n = std::min<size_t>(done.size(), 4);
        for (size_t i = 0; i < n; i++) got.push_back(std::move(done[i]));
        done.erase(done.begin(), done.begin() + n);
    }
    for (Decoded &d : got) {
        Entry &e = entries[d.key];
        if (d.w == 0) { e.state = 3; continue; }
        Placed at{};
        if (!place(d.w, d.h, at)) { e.state = 0; continue; }  // atlas busy with this frame's pictures: later
        at.w = (uint16_t)d.w, at.h = (uint16_t)d.h;
        int lw = d.w, lh = d.h;
        for (int k = 0; k < MIPS; k++) {
            D3D11_BOX box = {(UINT)(at.x >> k), (UINT)(at.y >> k), 0, (UINT)((at.x >> k) + lw), (UINT)((at.y >> k) + lh), 1};
            ctx->UpdateSubresource(atlas_tex, D3D11CalcSubresource(k, at.slice, MIPS), &box, d.levels[k].data(), lw * 4,
                                   0);
            lw = std::max(1, (lw + 1) / 2), lh = std::max(1, (lh + 1) / 2);
        }
        e.at = at;
        e.state = 2;
    }
}

}  // namespace texpack
