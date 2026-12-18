#!/bin/bash
# Builds the Meta Quest APK (Git Bash on Windows): the native library with the NDK, then the package with the SDK's
# build-tools - no Gradle. Output: android/resvr-quest.apk (signed with a local debug key).
#   SDK: %LOCALAPPDATA%\Android\Sdk (cmdline-tools, ndk 28.2.13676358, build-tools 35.0.1, platforms android-32, cmake 3.31.6)
#   JDK: any (keytool / apksigner)
set -e
cd "$(dirname "$0")"
SDK=$(cygpath -m "${ANDROID_HOME:-$LOCALAPPDATA/Android/Sdk}")
NDK="$SDK/ndk/28.2.13676358"
BT="$SDK/build-tools/35.0.1"
CM="$SDK/cmake/3.31.6/bin"
PLATFORM="$SDK/platforms/android-32/android.jar"
if [ -z "$JAVA_HOME" ]; then JAVA_HOME=$(ls -d "/c/Program Files/Eclipse Adoptium/"jdk-* 2>/dev/null | tail -1); fi
export JAVA_HOME PATH="$JAVA_HOME/bin:$PATH"
# (default: the American disc, SLUS_010.87, 60 Hz - as build60 on the PC; "pal": the European one, 50 Hz)
# ("release": the published APK - the American disc only, no development tools, no weapon models built in)
EXTRA=""
if [ "$1" = "pal" ]; then B=build_pal OUT=resvr-quest-pal.apk PAL=ON
elif [ "$1" = "release" ]; then B=build_release OUT=resvr-quest-release.apk PAL=OFF
    EXTRA="-DPSXVR_DEV=OFF -DRESVR_EMBED_WEAPONS=OFF -DRESVR_RELEASE=ON"
else B=build OUT=resvr-quest.apk PAL=OFF; fi

"$CM/cmake.exe" -S . -B $B -G Ninja -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-32 -DCMAKE_BUILD_TYPE=Release -DPSX_PAL=$PAL $EXTRA \
    -DCMAKE_MAKE_PROGRAM="$CM/ninja.exe" > /dev/null
"$CM/cmake.exe" --build $B -j 12

rm -rf apk && mkdir -p apk/lib/arm64-v8a
"$NDK/toolchains/llvm/prebuilt/windows-x86_64/bin/llvm-strip.exe" -o apk/lib/arm64-v8a/libresurvivor.so $B/libresurvivor.so
cp ../third_party/openxr_android/aar/jni/arm64-v8a/libopenxr_loader.so apk/lib/arm64-v8a/

"$BT/aapt2.exe" compile --dir res -o apk/res.zip
"$BT/aapt2.exe" link -o apk/unaligned.apk -I "$PLATFORM" --manifest AndroidManifest.xml apk/res.zip
(cd apk && zip -q -r -0 unaligned.apk lib)  # (native libraries stored, page aligned below, loaded in place)
"$BT/zipalign.exe" -f -p 16384 apk/unaligned.apk apk/aligned.apk

KS=debug.keystore
if [ ! -f "$KS" ]; then
    keytool -genkeypair -keystore "$KS" -storepass android -keypass android -alias androiddebugkey \
        -dname "CN=Android Debug,O=Android,C=US" -keyalg RSA -keysize 2048 -validity 10000 > /dev/null
fi
"$BT/apksigner.bat" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android --out $OUT apk/aligned.apk
"$BT/apksigner.bat" verify $OUT && ls -la $OUT
