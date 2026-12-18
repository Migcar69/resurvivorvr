// Quest (Android) build: the few Win32 calls the VR layer makes, so its sources compile unchanged. No windows, no
// keyboard: messages are never pending, keys never down; message boxes go to the log.
#pragma once
#include <d3d11.h>
#include <dirent.h>
#include <fnmatch.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>
#include <chrono>

typedef void *HWND;
typedef void *HANDLE;
typedef void *HINSTANCE;
typedef intptr_t LRESULT;
typedef uintptr_t WPARAM;
typedef intptr_t LPARAM;
typedef uint32_t DWORD;
typedef uint16_t WORD;
typedef int32_t LONG;
#define CALLBACK
#define WINAPI
#define MAX_PATH 260
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define MB_OK 0
#define MB_ICONERROR 0x10
#define PM_REMOVE 1
#define WM_CLOSE 0x10
#define VK_F5 0x74

struct MSG { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; };
void quest_pump();  // (main_android.cpp: the activity's events, looked at where the PC looks at its window's)
inline BOOL PeekMessageA(MSG *, HWND, UINT, UINT, UINT) { quest_pump(); return FALSE; }
inline LRESULT DispatchMessageA(const MSG *) { return 0; }
inline BOOL TranslateMessage(const MSG *) { return FALSE; }
inline LRESULT DefWindowProcA(HWND, UINT, WPARAM, LPARAM) { return 0; }
inline short GetAsyncKeyState(int) { return 0; }
inline BOOL IsIconic(HWND) { return FALSE; }
inline void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
void quest_message(const char *text);  // (main_android.cpp: the log)
inline int MessageBoxA(HWND, const char *text, const char *, UINT) { quest_message(text); return 1; }

struct SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; };
inline void GetLocalTime(SYSTEMTIME *t) {
    time_t now = time(nullptr);
    struct tm lt;
    localtime_r(&now, &lt);
    t->wYear = (WORD)(lt.tm_year + 1900), t->wMonth = (WORD)(lt.tm_mon + 1), t->wDayOfWeek = (WORD)lt.tm_wday;
    t->wDay = (WORD)lt.tm_mday, t->wHour = (WORD)lt.tm_hour, t->wMinute = (WORD)lt.tm_min, t->wSecond = (WORD)lt.tm_sec;
    t->wMilliseconds = 0;
}

inline DWORD GetEnvironmentVariableA(const char *name, char *buf, DWORD size) {
    const char *v = getenv(name);
    if (!v || strlen(v) + 1 > size) return 0;
    strcpy(buf, v);
    return (DWORD)strlen(v);
}

// FindFirstFileA / FindNextFileA over a directory and a wildcard ("states\\snap_*.st")
struct WIN32_FIND_DATAA { char cFileName[MAX_PATH]; };
struct QuestFind { DIR *d; std::string pattern; };
inline bool quest_find_next(QuestFind *f, WIN32_FIND_DATAA *fd) {
    while (dirent *e = readdir(f->d)) {
        if (fnmatch(f->pattern.c_str(), e->d_name, 0) == 0) {
            snprintf(fd->cFileName, MAX_PATH, "%s", e->d_name);
            return true;
        }
    }
    return false;
}
inline HANDLE FindFirstFileA(const char *spec, WIN32_FIND_DATAA *fd) {
    std::string s = spec;
    for (char &c : s) if (c == '\\') c = '/';
    size_t k = s.find_last_of('/');
    std::string dir = k == std::string::npos ? "." : s.substr(0, k), pat = k == std::string::npos ? s : s.substr(k + 1);
    DIR *d = opendir(dir.c_str());
    if (!d) return INVALID_HANDLE_VALUE;
    QuestFind *f = new QuestFind{d, pat};
    if (!quest_find_next(f, fd)) {
        closedir(d);
        delete f;
        return INVALID_HANDLE_VALUE;
    }
    return f;
}
inline BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA *fd) { return quest_find_next((QuestFind *)h, fd) ? TRUE : FALSE; }
inline BOOL FindClose(HANDLE h) {
    QuestFind *f = (QuestFind *)h;
    closedir(f->d);
    delete f;
    return TRUE;
}
#include <sys/stat.h>
inline BOOL CreateDirectoryA(const char *path, void *) { return mkdir(path, 0775) == 0; }
inline BOOL CopyFileA(const char *from, const char *to, BOOL fail_if_exists) {
    if (fail_if_exists) { if (FILE *t = fopen(to, "rb")) { fclose(t); return FALSE; } }
    FILE *a = fopen(from, "rb");
    if (!a) return FALSE;
    FILE *b = fopen(to, "wb");
    if (!b) { fclose(a); return FALSE; }
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, a)) > 0) fwrite(buf, 1, n, b);
    fclose(a), fclose(b);
    return TRUE;
}

// ---- timing
union LARGE_INTEGER { struct { uint32_t LowPart; int32_t HighPart; }; long long QuadPart; };
inline BOOL QueryPerformanceCounter(LARGE_INTEGER *c) {
    c->QuadPart = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    return TRUE;
}
inline BOOL QueryPerformanceFrequency(LARGE_INTEGER *f) { f->QuadPart = 1000000000LL; return TRUE; }

// ---- the part of GDI the VR panels use (text with Android's own font; src/android/gdi_mini.cpp)
typedef uint32_t COLORREF;
#define RGB(r, g, b) ((COLORREF)(((uint8_t)(r)) | ((uint32_t)(uint8_t)(g) << 8) | ((uint32_t)(uint8_t)(b) << 16)))
struct GdiObject;
typedef GdiObject *HGDIOBJ;
typedef GdiObject *HBITMAP;
typedef GdiObject *HBRUSH;
typedef GdiObject *HFONT;
struct GdiDC;
typedef GdiDC *HDC;
struct RECT { LONG left, top, right, bottom; };
struct POINT { LONG x, y; };
struct BITMAPINFOHEADER {
    DWORD biSize; LONG biWidth, biHeight; WORD biPlanes, biBitCount; DWORD biCompression, biSizeImage;
    LONG biXPelsPerMeter, biYPelsPerMeter; DWORD biClrUsed, biClrImportant;
};
struct RGBQUAD { uint8_t rgbBlue, rgbGreen, rgbRed, rgbReserved; };
struct BITMAPINFO { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; };
#pragma pack(push, 2)
struct BITMAPFILEHEADER { WORD bfType; DWORD bfSize; WORD bfReserved1, bfReserved2; DWORD bfOffBits; };
#pragma pack(pop)
struct BITMAP { LONG bmType, bmWidth, bmHeight, bmWidthBytes; WORD bmPlanes, bmBitsPixel; void *bmBits; };
#define DIB_RGB_COLORS 0
#define TRANSPARENT 1
#define FW_SEMIBOLD 600
#define DEFAULT_CHARSET 1
#define ANTIALIASED_QUALITY 4
#define HALFTONE 4
#define SRCCOPY 0x00CC0020
#define IMAGE_BITMAP 0
#define LR_LOADFROMFILE 0x10
#define LR_CREATEDIBSECTION 0x2000
#define DT_LEFT 0
#define DT_CENTER 1
#define DT_RIGHT 2
#define DT_VCENTER 4
#define DT_BOTTOM 8
#define DT_SINGLELINE 0x20
HDC CreateCompatibleDC(HDC);
BOOL DeleteDC(HDC);
HBITMAP CreateDIBSection(HDC, const BITMAPINFO *, UINT, void **bits, HANDLE, DWORD);
HGDIOBJ SelectObject(HDC, HGDIOBJ);
BOOL DeleteObject(HGDIOBJ);
HBRUSH CreateSolidBrush(COLORREF);
int FillRect(HDC, const RECT *, HBRUSH);
int FrameRect(HDC, const RECT *, HBRUSH);
HFONT CreateFontA(int height, int, int, int, int weight, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, const char *);
int SetBkMode(HDC, int);
COLORREF SetTextColor(HDC, COLORREF);
int DrawTextA(HDC, const char *text, int n, RECT *r, UINT format);
BOOL GdiFlush();
inline BOOL InflateRect(RECT *r, int dx, int dy) { r->left -= dx, r->top -= dy, r->right += dx, r->bottom += dy; return TRUE; }
inline int SetStretchBltMode(HDC, int) { return 1; }
inline BOOL SetBrushOrgEx(HDC, int, int, POINT *) { return TRUE; }
BOOL StretchBlt(HDC dst, int x, int y, int w, int h, HDC src, int sx, int sy, int sw, int sh, DWORD rop);
HANDLE LoadImageA(HINSTANCE, const char *name, UINT type, int, int, UINT flags);
int GetObject(HGDIOBJ, int size, void *out);
