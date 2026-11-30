# StepMania for Android

This directory is the Gradle project for the Android build. The game itself is
the regular StepMania source tree, built by CMake into `libStepMania.so` and run
by a `NativeActivity`.

## Building

Requirements: JDK 17, the Android SDK with platform 35, NDK `27.2.12479018`
and CMake `3.22.1` (all preinstalled in the devcontainer), plus `nasm` for
ffmpeg's x86 assembly.

```sh
git submodule update --init --recursive
cd android
./gradlew assembleDebug                       # all ABIs
./gradlew assembleDebug -PsmAbis=x86_64       # just the emulator ABI (much faster)
./gradlew assembleDebug -PsmWithFfmpeg=false  # skip ffmpeg (no movie backgrounds)
```

The APK is written to `Build/android/app/outputs/apk/debug/`. Native build
trees go to `Build/android/cxx/`.

Supported ABIs: `arm64-v8a`, `armeabi-v7a`, `x86_64` and `x86`. The minimum
Android version is 8.0 (API 26), the first with AAudio.

If submodules were checked out on Windows with `core.autocrlf=true`, ffmpeg's
`configure` script will have CRLF line endings and fail with "not found".
Re-check out that submodule with `git -C extern/ffmpeg config core.autocrlf false`
followed by `git -C extern/ffmpeg rm -r --cached -q . && git -C extern/ffmpeg reset --hard`.

## Where files live

* **User data**: `/sdcard/StepMania/` (`Songs`, `Courses`, `Themes`,
  `NoteSkins`, `Packages`, `Save`, `Logs`, `Screenshots`, ...). Add songs as
  `Songs/<Pack>/<Song>/` over USB or with a file manager. This needs "All
  files access" on Android 11+ (the storage permission on older versions). The
  game doesn't start without it: each launch explains why it's needed and
  offers a button to grant it.
* **Game data**: the bundled `Themes`, `NoteSkins`, `Data`, etc. are stored
  uncompressed under `assets/` in the APK and read from there in place (an
  `apk` mount, see `ArchHooks_Android.cpp`); nothing is unpacked. The build
  checks that every asset is stored uncompressed, though compressed ones (from
  a hand-repacked APK) still work, just slower to seek. The user data folder is
  mounted on top, like `~/.stepmania-5.1` on Linux, so a file there overrides
  the bundled one of the same name.
* **Song cache**: the app's cache directory.

## Input

* **Game controllers**: anything Android reports as a gamepad or joystick
  (Xbox, PlayStation, Switch Pro and generic Bluetooth pads, arcade sticks,
  USB dance pads). Each one becomes a `Joy` device. Controllers keep their
  number across disconnects, and hot-plugging is supported.
  * Pads with Android's standard layout get a default mapping in the dance
    game: D-pad and the face buttons (X=left, B=right, Y=up, A=down) are the
    arrows, L1/R1 are up-left/up-right, Start is Start, Select is Back. Other
    games get menu navigation, Start and Back.
  * Generic HID joysticks (most dance pads) report numbered buttons. Known
    pads are auto-mapped by name as on desktop; for the rest, use
    *Options → Config Key/Joy Mappings*.
* **Keyboards** (USB or Bluetooth) work as on desktop, with the same default
  key bindings.
* The system **Back** button/gesture is StepMania's Back (Escape).
* **Touch** acts as a mouse (left click at the touch position).

## Testing a controller on the emulator

The emulator has no gamepad, but on a rooted (`userdebug`) image
`tools/vpad.c` creates one with Linux `uinput`, which Android then detects and
classifies exactly like a real USB pad:

```sh
$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin/clang \
    --target=x86_64-linux-android26 -O2 -o vpad tools/vpad.c
adb root && adb push vpad /data/local/tmp/
adb shell 'mkfifo /data/local/tmp/vpad.fifo; setsid sh -c \
    "tail -f /data/local/tmp/vpad.fifo | /data/local/tmp/vpad xbox" </dev/null >/dev/null 2>&1 &'
adb shell 'echo "tap START" > /data/local/tmp/vpad.fifo'
adb shell 'echo "axis HAT0Y 1" > /data/local/tmp/vpad.fifo'   # D-pad down
adb shell 'echo quit > /data/local/tmp/vpad.fifo'             # unplug
```

`vpad dancepad` instead creates a generic HID joystick with numbered buttons,
like most USB dance pads.

## Implementation notes

| Piece | Source |
| --- | --- |
| Entry point, lifecycle, JNI helpers | `src/archutils/Android/` |
| EGL window (render resolution, pause/resume) | `src/arch/LowLevelWindow/LowLevelWindow_Android.*` |
| Keyboard, gamepad and touch input | `src/arch/InputHandler/InputHandler_Android.*` |
| Default gamepad mapping | `GetAndroidGamepadMapping()` in `src/InputMapper.cpp` |
| Audio (AAudio) | `src/arch/Sound/RageSoundDriver_AAudio.*` |
| Movies (decoding thread, MediaCodec, YUV shader) | `src/arch/MovieTexture/MovieTexture_FFMpeg.*`, `MovieTexture_Generic.*` |
| Paths, filesystem mounts | `src/arch/ArchHooks/ArchHooks_Android.*` |
| Renderer (OpenGL ES 2.0, shader-emulated fixed function) | `src/RageDisplay_GLES2.*` |
| Launcher, storage permission | `android/app/src/main/java/` |

### Display

* The game is always fullscreen in its Android window, so the Windowed,
  display, aspect ratio, refresh rate and fullscreen-type options are hidden
  (`Themes/_fallback/metrics.ini`). Cel shading isn't implemented by the GLES2
  renderer, so that option is hidden too.
* *Display Resolution* picks the **render resolution**: the game renders at
  that height (720 by default, capped at the window's height) with the
  window's shape, and the compositor scales it to the window. Higher is
  sharper, lower is faster.
* Layout is in StepMania's virtual theme units, so physical screen density
  (DPI) doesn't change the layout: the UI always fills the window. Touch
  positions are converted from physical window pixels to game pixels.
* The theme lays out for the window's aspect ratio whenever the layout is
  computed (startup, theme or game changes, Display options). If the window
  changes shape in between (freeform windows on ChromeOS/desktop mode,
  split screen, foldables), the render buffer follows the window immediately
  and the game is letterboxed inside it, because re-laying out requires a
  theme reload, which returns to the title screen, even mid-song. The next
  layout change adopts the new shape.

### Movies

* HD movies (1280x720 pixels or more, either orientation) are decoded by the device's hardware decoder
  (MediaCodec, through FFmpeg) when it supports the codec, and in software
  otherwise. `MovieHardwareDecoding=0` in `Preferences.ini` turns this off.
  The emulator's "hardware" decoder runs on the host and slows rendering
  down, so judge it on a real device.
* Movies are scaled down while decoding to the size that covers the render
  area, checking both width and height, so a portrait movie zoomed to fill
  the width keeps its detail while a 4K background costs about as much as a
  720p one. `MovieMaxHeight` overrides the render height used (0 = the render
  height).
