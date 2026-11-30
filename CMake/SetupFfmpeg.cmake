# The Android Gradle plugin always drives CMake with Ninja, so the Android
# build invokes make directly below instead of relying on $(MAKE).
if(CMAKE_GENERATOR MATCHES "Ninja" AND NOT ANDROID)
  message(
    FATAL_ERROR
      "You cannot use the Ninja generator when building the bundled ffmpeg library."
    )
endif()

set(SM_FFMPEG_SRC_DIR "${SM_EXTERN_DIR}/ffmpeg")
set(SM_FFMPEG_CONFIGURE_EXE "${SM_FFMPEG_SRC_DIR}/configure")

list(APPEND FFMPEG_CONFIGURE
            "${SM_FFMPEG_CONFIGURE_EXE}"
            "--disable-autodetect"
            "--disable-avdevice"
            "--disable-avfilter"
            "--disable-devices"
            "--disable-doc"
            "--disable-filters"
            "--disable-lzma"
            "--disable-network"
            "--disable-postproc"
            "--disable-programs"
            "--disable-swresample"
            "--disable-vaapi"
            "--disable-bzlib"
            "--enable-pthreads"
            "--enable-static"
            "--enable-zlib"
            "--prefix=/")

if(CMAKE_POSITION_INDEPENDENT_CODE)
  list(APPEND FFMPEG_CONFIGURE "--enable-pic")
endif()

if(MACOSX)
  list(APPEND FFMPEG_CONFIGURE "--enable-cross-compile")
  list(APPEND FFMPEG_CONFIGURE "--enable-videotoolbox")
  list(APPEND FFMPEG_CONFIGURE "--extra-cflags=-mmacosx-version-min=11")
  if(CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
    list(APPEND FFMPEG_CONFIGURE "--arch=arm64" "--extra-cflags=-arch arm64" "--extra-ldflags=-arch arm64")
  elseif(CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
    list(APPEND FFMPEG_CONFIGURE "--arch=x86_64" "--extra-cflags=-arch x86_64" "--extra-ldflags=-arch x86_64")
  else()
    message(FATAL_ERROR
      "Unsupported macOS architecture: ${CMAKE_OSX_ARCHITECTURES}, set CMAKE_OSX_ARCHITECTURES to either arm64 or x86_64"
    )
  endif()
endif()

if(ANDROID)
  set(SM_FFMPEG_ABI_FLAGS "")
  if(ANDROID_ABI STREQUAL "arm64-v8a")
    set(SM_FFMPEG_ARCH "aarch64")
  elseif(ANDROID_ABI STREQUAL "armeabi-v7a")
    set(SM_FFMPEG_ARCH "arm")
    list(APPEND SM_FFMPEG_ABI_FLAGS "--cpu=armv7-a" "--enable-neon")
  elseif(ANDROID_ABI STREQUAL "x86_64")
    set(SM_FFMPEG_ARCH "x86_64")
  elseif(ANDROID_ABI STREQUAL "x86")
    set(SM_FFMPEG_ARCH "x86")
    # ffmpeg's 32-bit x86 assembly isn't position independent, and Android
    # refuses to load libraries with text relocations.
    list(APPEND SM_FFMPEG_ABI_FLAGS "--disable-asm")
  else()
    message(FATAL_ERROR "Unsupported Android ABI for ffmpeg: ${ANDROID_ABI}")
  endif()
  # The NDK's clang finds its own sysroot; it only needs to be told the target.
  set(SM_FFMPEG_TARGET_FLAG "--target=${CMAKE_C_COMPILER_TARGET}")
  list(APPEND FFMPEG_CONFIGURE
              "--enable-cross-compile"
              "--target-os=android"
              "--arch=${SM_FFMPEG_ARCH}"
              ${SM_FFMPEG_ABI_FLAGS}
              "--cc=${CMAKE_C_COMPILER}"
              "--cxx=${CMAKE_CXX_COMPILER}"
              "--ar=${CMAKE_AR}"
              "--nm=${CMAKE_NM}"
              "--ranlib=${CMAKE_RANLIB}"
              "--strip=${CMAKE_STRIP}"
              "--enable-pic"
              "--disable-encoders"
              "--disable-muxers"
              "--disable-bsfs"
              # Hardware decoding through MediaCodec; the H.264/HEVC
              # decoders need these bitstream filters.
              "--enable-jni"
              "--enable-mediacodec"
              "--enable-bsf=h264_mp4toannexb,hevc_mp4toannexb"
              "--extra-cflags=${SM_FFMPEG_TARGET_FLAG} -fPIC"
              "--extra-ldflags=${SM_FFMPEG_TARGET_FLAG}")
endif()

if(NOT WITH_EXTERNAL_WARNINGS)
  list(APPEND FFMPEG_CONFIGURE "--extra-cflags=-w")
endif()

if(ANDROID)
  list(APPEND SM_FFMPEG_MAKE "make")
else()
  list(APPEND SM_FFMPEG_MAKE $(MAKE))
endif()
if(WITH_FFMPEG_JOBS GREATER 0)
  list(APPEND SM_FFMPEG_MAKE "-j${WITH_FFMPEG_JOBS}")
endif()
list(APPEND SM_FFMPEG_MAKE "&&" "make" "DESTDIR=./dest" "install")

externalproject_add("ffmpeg"
                    SOURCE_DIR "${SM_FFMPEG_SRC_DIR}"
                    CONFIGURE_COMMAND ${FFMPEG_CONFIGURE}
                    BUILD_COMMAND "${SM_FFMPEG_MAKE}"
                    UPDATE_COMMAND ""
                    INSTALL_COMMAND ""
                    TEST_COMMAND ""
                    # Ninja needs to know these come out of the ffmpeg build.
                    BUILD_BYPRODUCTS "<BINARY_DIR>/dest/lib/libavformat.a"
                                     "<BINARY_DIR>/dest/lib/libavcodec.a"
                                     "<BINARY_DIR>/dest/lib/libswscale.a"
                                     "<BINARY_DIR>/dest/lib/libavutil.a")

externalproject_get_property("ffmpeg" BINARY_DIR)
set(SM_FFMPEG_LIB ${BINARY_DIR}/dest/lib)
set(SM_FFMPEG_INCLUDE ${BINARY_DIR}/dest/include)
