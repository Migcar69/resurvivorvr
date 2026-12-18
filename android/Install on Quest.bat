@echo off
rem Installs Resident Evil Survivor VR on a Meta Quest connected by USB (developer mode on, USB debugging allowed)
rem and copies your own disc image (.cue + .bin, in this folder) and the HDtextures folder (if there is one) to it.
setlocal enabledelayedexpansion
cd /d "%~dp0"
set PKG=com.resvr.quest
set DST=/sdcard/Android/data/%PKG%/files

rem adb: on the PATH, from the Android SDK, or from SideQuest
set ADB=
where adb >nul 2>nul && set ADB=adb
if not defined ADB if exist "%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe" set ADB="%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe"
if not defined ADB if exist "%APPDATA%\SideQuest\platform-tools\adb.exe" set ADB="%APPDATA%\SideQuest\platform-tools\adb.exe"
if not defined ADB (
    echo adb was not found. Install SideQuest or Android's platform-tools, or put adb.exe in this folder.
    pause & exit /b 1
)

%ADB% get-state >nul 2>nul
if errorlevel 1 (
    echo The Quest is not connected: plug it in with USB, put it on and allow USB debugging.
    pause & exit /b 1
)

set APK=
for %%f in (*.apk) do set APK=%%f
echo Installing !APK! ...
%ADB% install -r "!APK!" || (pause & exit /b 1)
rem (started once, the app creates its own files folder)
%ADB% shell am start -n %PKG%/android.app.NativeActivity >nul
timeout /t 4 /nobreak >nul
%ADB% shell am force-stop %PKG%
%ADB% shell mkdir -p %DST%/states

set FOUND=
for %%f in (*.cue *.bin) do (
    echo Copying %%f ...
    %ADB% push "%%f" "%DST%/%%f"
    set FOUND=1
)
if not defined FOUND echo No .cue / .bin here: copy your disc image into this folder and run this again.
if exist HDtextures (
    echo Copying HDtextures - it can take several minutes ...
    %ADB% shell mkdir -p %DST%/HDtextures
    %ADB% push HDtextures/. "%DST%/HDtextures/"
)
rem (files copied by adb belong to the 'shell' user: the app could not read them otherwise)
%ADB% shell "find %DST% -type d -exec chmod 777 {} +; find %DST% -type f -exec chmod 666 {} +"
echo.
echo Done. On the Quest: Library, Unknown Sources, Resident Evil Survivor VR.
pause
