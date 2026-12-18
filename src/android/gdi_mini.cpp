// Quest (Android) build: the few GDI calls the VR layer draws its panels with (the VR options, the grid of saves) -
// 32-bit top-down bitmaps, solid rectangles, single-line text in Android's own font (stb_truetype), stretched copies
// and the saves' .bmp pictures.
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <vector>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../../third_party/stb/stb_truetype.h"

struct GdiObject {
    enum Kind { BITMAP_, BRUSH, FONT } kind;
    explicit GdiObject(Kind k) : kind(k) {}
    virtual ~GdiObject() = default;
};
namespace {
struct Bitmap : GdiObject {
    int w = 0, h = 0;
    std::vector<uint8_t> px;  // BGRA, top row first
    Bitmap() : GdiObject(BITMAP_) {}
};
struct Brush : GdiObject {
    COLORREF c;
    explicit Brush(COLORREF c) : GdiObject(BRUSH), c(c) {}
};
struct Font : GdiObject {
    float px;  // character height (em) in pixels
    explicit Font(float px) : GdiObject(FONT), px(px) {}
};

// Android's font
struct TrueType {
    std::vector<unsigned char> data;
    stbtt_fontinfo info;
    bool ok = false;
    TrueType() {
        const char *paths[] = {"/system/fonts/Roboto-Medium.ttf", "/system/fonts/Roboto-Regular.ttf",
                               "/system/fonts/DroidSans.ttf", "/system/fonts/NotoSans-Regular.ttf"};
        for (const char *p : paths) {
            FILE *f = fopen(p, "rb");
            if (!f) continue;
            fseek(f, 0, SEEK_END);
            data.resize((size_t)ftell(f));
            fseek(f, 0, SEEK_SET);
            bool rd = fread(data.data(), 1, data.size(), f) == data.size();
            fclose(f);
            if (rd && stbtt_InitFont(&info, data.data(), stbtt_GetFontOffsetForIndex(data.data(), 0))) {
                ok = true;
                return;
            }
        }
    }
};
TrueType &font_file() {
    static TrueType t;
    return t;
}
}  // namespace

struct GdiDC {
    Bitmap *bmp = nullptr;
    Font *font = nullptr;
    COLORREF text = 0;
};

static void put(Bitmap *b, int x, int y, COLORREF c, int a = 255) {
    if (!b || x < 0 || y < 0 || x >= b->w || y >= b->h || a <= 0) return;
    uint8_t *p = &b->px[((size_t)y * b->w + x) * 4];
    int r = c & 255, g = (c >> 8) & 255, bl = (c >> 16) & 255;
    if (a >= 255) {
        p[0] = (uint8_t)bl, p[1] = (uint8_t)g, p[2] = (uint8_t)r;
    } else {
        p[0] = (uint8_t)((p[0] * (255 - a) + bl * a) / 255);
        p[1] = (uint8_t)((p[1] * (255 - a) + g * a) / 255);
        p[2] = (uint8_t)((p[2] * (255 - a) + r * a) / 255);
    }
}

HDC CreateCompatibleDC(HDC) { return new GdiDC; }
BOOL DeleteDC(HDC dc) { delete dc; return TRUE; }
HBITMAP CreateDIBSection(HDC, const BITMAPINFO *bi, UINT, void **bits, HANDLE, DWORD) {
    Bitmap *b = new Bitmap;
    b->w = bi->bmiHeader.biWidth;
    b->h = std::abs(bi->bmiHeader.biHeight);
    b->px.assign((size_t)b->w * b->h * 4, 0);
    if (bits) *bits = b->px.data();
    return b;
}
HGDIOBJ SelectObject(HDC dc, HGDIOBJ o) {
    if (!dc || !o) return nullptr;
    HGDIOBJ old = nullptr;
    if (o->kind == GdiObject::BITMAP_) old = dc->bmp, dc->bmp = (Bitmap *)o;
    else if (o->kind == GdiObject::FONT) old = dc->font, dc->font = (Font *)o;
    return old;
}
BOOL DeleteObject(HGDIOBJ o) { delete o; return TRUE; }
HBRUSH CreateSolidBrush(COLORREF c) { return new Brush(c); }
int FillRect(HDC dc, const RECT *r, HBRUSH b) {
    if (!dc || !dc->bmp || !b) return 0;
    COLORREF c = ((Brush *)b)->c;
    for (int y = std::max<int>(0, r->top); y < std::min<int>(dc->bmp->h, r->bottom); y++)
        for (int x = std::max<int>(0, r->left); x < std::min<int>(dc->bmp->w, r->right); x++) put(dc->bmp, x, y, c);
    return 1;
}
int FrameRect(HDC dc, const RECT *r, HBRUSH b) {
    if (!dc || !dc->bmp || !b) return 0;
    COLORREF c = ((Brush *)b)->c;
    for (int x = r->left; x < r->right; x++) put(dc->bmp, x, r->top, c), put(dc->bmp, x, r->bottom - 1, c);
    for (int y = r->top; y < r->bottom; y++) put(dc->bmp, r->left, y, c), put(dc->bmp, r->right - 1, y, c);
    return 1;
}
HFONT CreateFontA(int height, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, const char *) {
    return new Font((float)std::abs(height));
}
int SetBkMode(HDC, int) { return 1; }
COLORREF SetTextColor(HDC dc, COLORREF c) {
    COLORREF old = dc->text;
    dc->text = c;
    return old;
}
int DrawTextA(HDC dc, const char *text, int n, RECT *r, UINT fmt) {
    TrueType &tt = font_file();
    if (!dc || !dc->bmp || !text || !tt.ok) return 0;
    if (n < 0) n = (int)strlen(text);
    float scale = stbtt_ScaleForMappingEmToPixels(&tt.info, dc->font ? dc->font->px : 16.0f);
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&tt.info, &asc, &desc, &gap);
    // the width, to place it
    float width = 0;
    for (int i = 0; i < n; i++) {
        int adv, lsb;
        stbtt_GetCodepointHMetrics(&tt.info, (unsigned char)text[i], &adv, &lsb);
        width += adv * scale;
        if (i + 1 < n) width += scale * stbtt_GetCodepointKernAdvance(&tt.info, (unsigned char)text[i], (unsigned char)text[i + 1]);
    }
    float x = (float)r->left;
    if (fmt & DT_CENTER) x = r->left + (r->right - r->left - width) / 2;
    else if (fmt & DT_RIGHT) x = r->right - width;
    float lineh = (asc - desc) * scale;
    float top = (float)r->top;
    if (fmt & DT_VCENTER) top = r->top + (r->bottom - r->top - lineh) / 2;
    else if (fmt & DT_BOTTOM) top = r->bottom - lineh;
    int base = (int)lroundf(top + asc * scale);
    for (int i = 0; i < n; i++) {
        int cp = (unsigned char)text[i];
        int adv, lsb;
        stbtt_GetCodepointHMetrics(&tt.info, cp, &adv, &lsb);
        int x0, y0, x1, y1;
        float fx = x - floorf(x);
        stbtt_GetCodepointBitmapBoxSubpixel(&tt.info, cp, scale, scale, fx, 0, &x0, &y0, &x1, &y1);
        int gw = x1 - x0, gh = y1 - y0;
        if (gw > 0 && gh > 0) {
            std::vector<unsigned char> g((size_t)gw * gh);
            stbtt_MakeCodepointBitmapSubpixel(&tt.info, g.data(), gw, gh, gw, scale, scale, fx, 0, cp);
            int ox = (int)floorf(x) + x0, oy = base + y0;
            for (int yy = 0; yy < gh; yy++) {
                int py = oy + yy;
                if (py < r->top || py >= r->bottom) continue;
                for (int xx = 0; xx < gw; xx++) put(dc->bmp, ox + xx, py, dc->text, g[(size_t)yy * gw + xx]);
            }
        }
        x += adv * scale;
        if (i + 1 < n) x += scale * stbtt_GetCodepointKernAdvance(&tt.info, cp, (unsigned char)text[i + 1]);
    }
    return (int)lineh;
}
BOOL GdiFlush() { return TRUE; }

BOOL StretchBlt(HDC dst, int x, int y, int w, int h, HDC src, int sx, int sy, int sw, int sh, DWORD) {
    if (!dst || !dst->bmp || !src || !src->bmp || w <= 0 || h <= 0 || sw <= 0 || sh <= 0) return FALSE;
    Bitmap *s = src->bmp;
    for (int j = 0; j < h; j++) {  // (bilinear)
        float v = sy + (j + 0.5f) * sh / h - 0.5f;
        int v0 = std::clamp((int)floorf(v), 0, s->h - 1), v1 = std::min(v0 + 1, s->h - 1);
        float fv = std::clamp(v - v0, 0.0f, 1.0f);
        for (int i = 0; i < w; i++) {
            float u = sx + (i + 0.5f) * sw / w - 0.5f;
            int u0 = std::clamp((int)floorf(u), 0, s->w - 1), u1 = std::min(u0 + 1, s->w - 1);
            float fu = std::clamp(u - u0, 0.0f, 1.0f);
            const uint8_t *a = &s->px[((size_t)v0 * s->w + u0) * 4], *b = &s->px[((size_t)v0 * s->w + u1) * 4];
            const uint8_t *c = &s->px[((size_t)v1 * s->w + u0) * 4], *d = &s->px[((size_t)v1 * s->w + u1) * 4];
            int ch[3];
            for (int k = 0; k < 3; k++)
                ch[k] = (int)lroundf((a[k] * (1 - fu) + b[k] * fu) * (1 - fv) + (c[k] * (1 - fu) + d[k] * fu) * fv);
            put(dst->bmp, x + i, y + j, RGB(ch[2], ch[1], ch[0]));
        }
    }
    return TRUE;
}

// a 24-bit (or 32-bit) uncompressed .bmp
HANDLE LoadImageA(HINSTANCE, const char *name, UINT, int, int, UINT) {
    std::string path = name;
    for (char &c : path) if (c == '\\') c = '/';
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return nullptr;
    BITMAPFILEHEADER fh;
    BITMAPINFOHEADER ih;
    Bitmap *b = nullptr;
    if (fread(&fh, sizeof fh, 1, f) == 1 && fh.bfType == 0x4d42 && fread(&ih, sizeof ih, 1, f) == 1 &&
        (ih.biBitCount == 24 || ih.biBitCount == 32) && ih.biCompression == 0 && ih.biWidth > 0 && ih.biWidth < 8192 &&
        ih.biHeight != 0 && std::abs(ih.biHeight) < 8192) {
        b = new Bitmap;
        b->w = ih.biWidth, b->h = std::abs(ih.biHeight);
        b->px.assign((size_t)b->w * b->h * 4, 255);
        int bpp = ih.biBitCount / 8, row = (b->w * bpp + 3) & ~3;
        std::vector<uint8_t> line(row);
        fseek(f, fh.bfOffBits, SEEK_SET);
        for (int y = 0; y < b->h; y++) {
            if (fread(line.data(), 1, row, f) != (size_t)row) break;
            int dy = ih.biHeight > 0 ? b->h - 1 - y : y;
            for (int x = 0; x < b->w; x++) memcpy(&b->px[((size_t)dy * b->w + x) * 4], &line[x * bpp], 3);
        }
    }
    fclose(f);
    return b;
}
int GetObject(HGDIOBJ o, int size, void *out) {
    if (!o || o->kind != GdiObject::BITMAP_ || size < (int)sizeof(BITMAP)) return 0;
    Bitmap *b = (Bitmap *)o;
    BITMAP *bm = (BITMAP *)out;
    memset(bm, 0, sizeof *bm);
    bm->bmWidth = b->w, bm->bmHeight = b->h, bm->bmWidthBytes = b->w * 4, bm->bmPlanes = 1, bm->bmBitsPixel = 32;
    bm->bmBits = b->px.data();
    return sizeof(BITMAP);
}
