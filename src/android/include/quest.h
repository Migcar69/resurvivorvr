// Quest (Android) build: what the Android frontend (main_android.cpp) gives the VR layer.
#pragma once
#include <jni.h>
#include <EGL/egl.h>
#include <string>

struct QuestPlatform {
    JavaVM *vm = nullptr;
    jobject activity = nullptr;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLConfig config = nullptr;
    EGLContext context = EGL_NO_CONTEXT;
    std::string files_dir;  // where the disc image, the saves and the logs are (the app's external files folder)
};
extern QuestPlatform g_quest;
