cmake_minimum_required(VERSION 3.20)
# Meta Quest 3 (standalone, Android arm64): the same emulator, game module and VR layer as the PC build; Direct3D 11
# is provided by a small layer over OpenGL ES 3.2 (src/android/d3d11_gl.*), OpenXR through the Khronos Android loader.
# As the personal PC build ("build"): the PAL disc (Europe, 50 Hz), the weapons' models built in, development tools.
set(GAME_TITLE "Resident Evil Survivor VR")
project(resvr_quest CXX C)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(ROOT ${CMAKE_SOURCE_DIR}/..)
option(PSX_PAL "the disc is PAL (50 Hz)" ON)
option(PSXVR_DEV "development tools" ON)
option(RESVR_EMBED_WEAPONS "the weapons' models built in (personal builds only)" ON)
# Release build (build_apk.sh release): the American disc only (another is refused with a message), no development
# tools, no weapon models built in (rebuilt from the player's game, as on the PC)
option(RESVR_RELEASE "release build" OFF)
set(GAME_DISC "SLUS_010.87")
file(GLOB CORE_SRC ${ROOT}/src/core/*.cpp)
file(GLOB GAME_SRC ${ROOT}/src/game/*.cpp)
file(GLOB VR_SRC ${ROOT}/src/vr/*.cpp)
file(GLOB ANDROID_SRC ${ROOT}/src/android/*.cpp)
add_library(native_app_glue STATIC ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c)
add_library(resurvivor SHARED ${CORE_SRC} ${GAME_SRC} ${VR_SRC} ${ANDROID_SRC})
target_include_directories(resurvivor PRIVATE ${ANDROID_NDK}/sources/android/native_app_glue ${ROOT}/src/android
  ${ROOT}/src/android/include ${ROOT}/third_party/openxr/include ${ROOT}/third_party/stb)
add_library(openxr_loader SHARED IMPORTED)
set_target_properties(openxr_loader PROPERTIES IMPORTED_LOCATION ${ROOT}/third_party/openxr_android/aar/jni/arm64-v8a/libopenxr_loader.so)
target_link_libraries(resurvivor PRIVATE native_app_glue openxr_loader EGL GLESv3 aaudio android log)
set_target_properties(resurvivor PROPERTIES LINK_FLAGS "-u ANativeActivity_onCreate")
target_compile_definitions(resurvivor PRIVATE GAME_TITLE="${GAME_TITLE}" XR_USE_PLATFORM_ANDROID XR_USE_GRAPHICS_API_OPENGL_ES
  $<$<BOOL:${PSX_PAL}>:PSX_PAL> $<$<BOOL:${PSXVR_DEV}>:PSXVR_DEV> $<$<BOOL:${RESVR_EMBED_WEAPONS}>:RESVR_EMBED_WEAPONS>
  $<$<BOOL:${RESVR_RELEASE}>:RESVR_RELEASE> $<$<BOOL:${RESVR_RELEASE}>:GAME_DISC="${GAME_DISC}">)
target_compile_options(resurvivor PRIVATE -O2 -fno-strict-aliasing -Wno-unused-variable -Wno-unused-function -Wno-format
  -Wno-c++11-narrowing)
