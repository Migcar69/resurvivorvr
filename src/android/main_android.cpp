// Meta Quest (Android) frontend: the NativeActivity's thread boots the emulator from the disc image in the app's files
// folder, makes the OpenGL ES context OpenXR draws with, and runs the same VR frontend as the PC (vr_main). Sound
// goes out through AAudio. The activity's events are handled whenever the VR loop looks for window messages
// (PeekMessageA, include/windows.h).
//
// Files (adb push to /sdcard/Android/data/<package>/files/): the game's own .cue + .bin; the saves (states/), the
// options (vr_options.ini), the memory card and the log (psxvr.log) are kept there too.
#include <android/log.h>
#include <android_native_app_glue.h>
#include <aaudio/AAudio.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "../core/psx.h"
#include "../core/state.h"
#include "../game/game.h"
#include "quest.h"

using namespace psx;

QuestPlatform g_quest;
static android_app *g_app = nullptr;

void quest_message(const char *text) {
    __android_log_print(ANDROID_LOG_ERROR, "resvr", "%s", text);
    logf("%s", text);
}

// the activity's events (called by the VR loop through PeekMessageA)
void quest_pump() {
    if (!g_app) return;
    int events;
    android_poll_source *src = nullptr;
    while (ALooper_pollOnce(0, nullptr, &events, (void **)&src) >= 0) {
        if (src) src->process(g_app, src);
        if (g_app->destroyRequested) {
            M.quit = true;
            return;
        }
    }
}

// ---------------------------------------------------------------- disc and boot (as the PC frontend)
namespace psx { bool cdrom_read_file(const std::string &path, std::vector<u8> &out); }
std::string g_boot_name;  // the disc's program (SYSTEM.CNF BOOT): the game module picks its addresses by it

static std::string find_cue(const std::string &dir) {
    DIR *d = opendir(dir.c_str());
    if (!d) return "";
    std::string found;
    while (dirent *e = readdir(d)) {
        std::string n = e->d_name;
        // (with more than one: the one of this build's region, as the PC)
#ifdef PSX_PAL
        const char *region = "Europe";
#else
        const char *region = "USA";
#endif
        if (n.size() > 4 && strcasecmp(n.c_str() + n.size() - 4, ".cue") == 0 && (found.empty() || strstr(n.c_str(), region)))
            found = dir + "/" + n;
    }
    closedir(d);
    return found;
}

static bool boot(const std::string &cue) {
    M.ram = new u8[RAM_SIZE]();
    if (!cdrom_open(cue)) {
        quest_message(("Cannot open disc image: " + cue).c_str());
        return false;
    }
    std::vector<u8> sys, exe;
    std::string boot_name = "PSX.EXE";
    if (cdrom_read_file("SYSTEM.CNF", sys)) {
        std::string s(sys.begin(), sys.end());
        size_t p = s.find("cdrom:");
        if (p != std::string::npos) {
            size_t a = s.find_first_not_of("\\", p + 6);
            size_t b = s.find_first_of(";\r\n", a);
            boot_name = s.substr(a, b - a);
        }
    }
#ifdef GAME_DISC
    if (boot_name.find(GAME_DISC) == std::string::npos) {
        quest_message(("This disc (" + boot_name + ") is not the version this program is made for: " GAME_DISC ".").c_str());
        return false;
    }
#endif
    if (!cdrom_read_file(boot_name, exe) || exe.size() < 0x800) return false;
    u32 pc, gp, taddr, tsize, sp, spoff;
    memcpy(&pc, &exe[0x10], 4);
    memcpy(&gp, &exe[0x14], 4);
    memcpy(&taddr, &exe[0x18], 4);
    memcpy(&tsize, &exe[0x1c], 4);
    memcpy(&sp, &exe[0x30], 4);
    memcpy(&spoff, &exe[0x34], 4);
    memcpy(ram_ptr(taddr), &exe[0x800], std::min<size_t>(tsize, exe.size() - 0x800));
    gpu_init();
    spu_init();
    mdec_init();
    cdrom_init();
    pad_init();
    g_pads[0].type = PAD_GUNCON;  // (as the PC in VR: a GunCon in port 1, aimed by the pistol in the hand)
    g_pads[1].type = PAD_NONE;
    bios_init();
    hw_init();
    cpu_reset(pc, gp, sp ? sp + spoff : 0x801ffff0);
    logf("boot %s pc=%08x", boot_name.c_str(), pc);
    g_boot_name = boot_name;
    return true;
}

// ---------------------------------------------------------------- the picture and snapshots (as the PC frontend)
static void display_to_rgba(std::vector<u32> &px, int &w, int &h) {
    DisplayInfo d = gpu_display();
    w = d.w;
    h = d.h;
    px.assign((size_t)w * h, 0xff000000);
    if (!d.enabled) return;
    const u16 *vr = gpu_vram();
    for (int y = 0; y < h; y++) {
        int vy = (d.y + y) & 511;
        if (d.rgb24) {
            const u8 *row = (const u8 *)(vr + vy * 1024);
            for (int x = 0; x < w; x++) {
                size_t o = (size_t)(d.x * 2 + x * 3) % 2048;
                u8 r = row[o], g = row[(o + 1) % 2048], b = row[(o + 2) % 2048];
                px[(size_t)y * w + x] = 0xff000000 | r | (g << 8) | (b << 16);
            }
        } else {
            for (int x = 0; x < w; x++) {
                u16 p = vr[vy * 1024 + ((d.x + x) & 1023)];
                u32 r = (p & 31) << 3, g = ((p >> 5) & 31) << 3, b = ((p >> 10) & 31) << 3;
                px[(size_t)y * w + x] = 0xff000000 | r | (g << 8) | (b << 16);
            }
        }
    }
}
static void save_bmp(const char *path, const std::vector<u32> &px, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int row = w * 3, pad = (4 - row % 4) % 4;
    u32 size = 54 + (row + pad) * h;
    u8 hdr[54] = {'B', 'M'};
    memcpy(hdr + 2, &size, 4);
    u32 off = 54, ihs = 40, planes_bpp = 1 | (24 << 16);
    memcpy(hdr + 10, &off, 4);
    memcpy(hdr + 14, &ihs, 4);
    memcpy(hdr + 18, &w, 4);
    memcpy(hdr + 22, &h, 4);
    memcpy(hdr + 26, &planes_bpp, 4);
    fwrite(hdr, 1, 54, f);
    for (int y = h - 1; y >= 0; y--) {
        for (int x = 0; x < w; x++) {
            u32 p = px[(size_t)y * w + x];
            u8 bgr[3] = {(u8)(p >> 16), (u8)(p >> 8), (u8)p};
            fwrite(bgr, 1, 3, f);
        }
        u8 z[3] = {0, 0, 0};
        fwrite(z, 1, pad, f);
    }
    fclose(f);
}

void frontend_get_frame(std::vector<u32> &px, int &w, int &h) { display_to_rgba(px, w, h); }

std::string frontend_snapshot(const std::string &notes) {
    mkdir("states", 0775);
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    char name[64];
    // the American disc's states apart (usa_snap_...): a state only runs with the disc it was made with
    bool usa = g_boot_name.find("SLUS") != std::string::npos;
    snprintf(name, sizeof name, "states/%ssnap_%04d%02d%02d_%02d%02d%02d", usa ? "usa_" : "", t.tm_year + 1900,
             t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    std::string base = name;
    bool ok = state_save((base + ".st").c_str());
    std::vector<u32> px;
    int w, h;
    display_to_rgba(px, w, h);
    save_bmp((base + ".bmp").c_str(), px, w, h);
    if (FILE *f = fopen((base + ".txt").c_str(), "w")) {
        fprintf(f, "state %s\nport1 %d\ngte_h_override %d\n%s\n", ok ? "ok" : "FAILED", g_pads[0].type, g_gte_h_override,
                notes.c_str());
        fclose(f);
    }
    logf("snapshot %s (%s)", base.c_str(), ok ? "ok" : "failed");
    return base.substr(7);
}

// ---------------------------------------------------------------- sound (AAudio, 44.1 kHz stereo)
// The stream is opened again when the system takes it away (a change of the audio output disconnects it).
static AAudioStream *g_stream = nullptr;
static std::atomic<bool> g_audio_lost{false};
static std::atomic<long long> g_cb_frames{0}, g_cb_got{0};
static std::atomic<int> g_cb_peak{0};
static aaudio_data_callback_result_t audio_cb(AAudioStream *, void *, void *data, int32_t frames) {
    s16 *o = (s16 *)data;
    int got = spu_fetch(o, frames);
    int pk = 0;
    for (int i = 0; i < got * 2; i++) pk = std::max(pk, std::abs((int)o[i]));
    if (pk > g_cb_peak) g_cb_peak = pk;
    g_cb_frames += frames, g_cb_got += got;
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static void audio_error(AAudioStream *, void *, aaudio_result_t err) {
    g_audio_lost = true;  // (reopened from frontend_audio_pump: not allowed in this callback)
}
static bool audio_open() {
    AAudioStreamBuilder *b = nullptr;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return false;
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(b, 2);
    AAudioStreamBuilder_setSampleRate(b, 44100);
    AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setContentType(b, AAUDIO_CONTENT_TYPE_SONIFICATION);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setDataCallback(b, audio_cb, nullptr);
    AAudioStreamBuilder_setErrorCallback(b, audio_error, nullptr);
    // the app's package (from .../Android/data/<package>/files): without it the system mutes the stream (AppOps
    // finds no package to allow it) and Horizon's audio service does not tie it to the app
    {
        static std::string pkg;
        if (pkg.empty()) {
            const std::string &d = g_quest.files_dir;
            size_t a = d.find("/Android/data/");
            if (a != std::string::npos) pkg = d.substr(a + 14, d.find('/', a + 14) - (a + 14));
            if (pkg.empty()) pkg = "com.resvr.quest";
        }
        AAudioStreamBuilder_setPackageName(b, pkg.c_str());
    }
    aaudio_result_t r = AAudioStreamBuilder_openStream(b, &g_stream);
    AAudioStreamBuilder_delete(b);
    if (r != AAUDIO_OK) {
        logf("audio: AAudio open failed %d (%s)", (int)r, AAudio_convertResultToText(r));
        g_stream = nullptr;
        return false;
    }
    r = AAudioStream_requestStart(g_stream);
    logf("audio: AAudio %d Hz, %d ch, format %d, burst %d frames, device %d, start %s", AAudioStream_getSampleRate(g_stream),
         AAudioStream_getChannelCount(g_stream), (int)AAudioStream_getFormat(g_stream),
         AAudioStream_getFramesPerBurst(g_stream), AAudioStream_getDeviceId(g_stream), AAudio_convertResultToText(r));
    return true;
}
bool frontend_audio_init() { return audio_open(); }
void frontend_audio_pump() {
    if (g_audio_lost.exchange(false)) {
        logf("audio: stream lost, opening it again");
        if (g_stream) AAudioStream_close(g_stream), g_stream = nullptr;
        audio_open();
    }
    int pend = 0;  // (this core's SPU keeps its own ring: no backlog to cut here)
    static auto last = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    if (now - last > std::chrono::seconds(10)) {
        last = now;
        logf("audio: state %s, asked %lld frames, given %lld, peak %d, waiting %d, xruns %d",
             g_stream ? AAudio_convertStreamStateToText(AAudioStream_getState(g_stream)) : "none", (long long)g_cb_frames,
             (long long)g_cb_got, (int)g_cb_peak, pend, g_stream ? AAudioStream_getXRunCount(g_stream) : -1);
        g_cb_frames = 0, g_cb_got = 0, g_cb_peak = 0;
    }
}

// ---------------------------------------------------------------- EGL (the context OpenXR draws with)
static bool egl_init() {
    EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, nullptr, nullptr)) return false;
    const EGLint attrs[] = {EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 0,
                            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
    EGLConfig cfg;
    EGLint n = 0;
    if (!eglChooseConfig(d, attrs, &cfg, 1, &n) || n < 1) return false;
    const EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION_KHR, 3, EGL_CONTEXT_MINOR_VERSION_KHR, 2, EGL_NONE};
    EGLContext c = eglCreateContext(d, cfg, EGL_NO_CONTEXT, ca);
    if (c == EGL_NO_CONTEXT) return false;
    const EGLint pa[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    EGLSurface s = eglCreatePbufferSurface(d, cfg, pa);
    if (!eglMakeCurrent(d, s, s, c)) return false;
    g_quest.display = d, g_quest.config = cfg, g_quest.context = c;
    return true;
}

int vr_main(int argc, char **argv);

static void on_cmd(android_app *app, int32_t cmd) {
    if (cmd == APP_CMD_DESTROY) M.quit = true;
}

void android_main(android_app *app) {
    g_app = app;
    app->onAppCmd = on_cmd;
    g_quest.vm = app->activity->vm;
    g_quest.activity = app->activity->clazz;
    g_quest.files_dir = app->activity->externalDataPath ? app->activity->externalDataPath : "";
    mkdir(g_quest.files_dir.c_str(), 0775);
    chdir(g_quest.files_dir.c_str());
    __android_log_print(ANDROID_LOG_INFO, "resvr", "files folder: %s", g_quest.files_dir.c_str());
    logf("%s (Meta Quest) - files folder %s", GAME_TITLE, g_quest.files_dir.c_str());
    // the Java side of the loader and of OpenXR wants this thread attached to the VM
    JNIEnv *env = nullptr;
    app->activity->vm->AttachCurrentThread(&env, nullptr);
    std::string cue = find_cue(g_quest.files_dir);
    if (cue.empty()) {
        quest_message("Disc image not found: copy your own .cue and .bin of the game into the app's files folder "
                      "(Android/data/<package>/files).");
    } else if (!egl_init()) {
        quest_message("OpenGL ES 3.2 context: not available");
    } else if (boot(cue)) {
        game::install_capture_hooks();
        vr_main(0, nullptr);
    }
    app->activity->vm->DetachCurrentThread();
    ANativeActivity_finish(app->activity);
    while (!app->destroyRequested) quest_pump(), usleep(10000);
    // The process ends with the game: Android keeps it alive and starts android_main again in it on the next launch,
    // with every global of the last run still set (the emulator, the code hooks - their table overflowed -, OpenXR
    // and EGL state): the game did not start again after being closed (15 Dec).
    _exit(0);
}
