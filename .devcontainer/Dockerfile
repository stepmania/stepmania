# StepMania Android port: Linux host toolchain + Android SDK/NDK.
# x86_64 only: Google ships Linux SDK/NDK host tools for x86_64.
FROM --platform=linux/amd64 mcr.microsoft.com/devcontainers/base:ubuntu-24.04

ARG CMDLINE_TOOLS=11076708        # https://developer.android.com/studio#command-tools
ARG ANDROID_API=35
ARG BUILD_TOOLS=35.0.0
ARG NDK=27.2.12479018             # r27c LTS - keep in sync with ndkVersion in Gradle
ARG SDK_CMAKE=3.22.1              # used by AGP's externalNativeBuild
ARG DESKTOP_DEPS=true             # also install deps for the native Linux build (GLES2 renderer testing)

ENV JAVA_HOME=/usr/lib/jvm/java-17-openjdk-amd64 \
    ANDROID_HOME=/opt/android-sdk \
    ANDROID_SDK_ROOT=/opt/android-sdk \
    ANDROID_NDK_ROOT=/opt/android-sdk/ndk/${NDK} \
    ANDROID_NDK_HOME=/opt/android-sdk/ndk/${NDK}
ENV PATH=$PATH:$ANDROID_HOME/cmdline-tools/latest/bin:$ANDROID_HOME/platform-tools

# Host build tools. make/autotools/nasm/pkg-config are for ffmpeg's configure-based
# build (SetupFfmpeg.cmake refuses Ninja) and the other autotools-style externs.
RUN apt-get update && apt-get install -y --no-install-recommends \
      openjdk-17-jdk-headless \
      build-essential cmake ninja-build ccache pkg-config \
      autoconf automake libtool nasm yasm \
      python3 unzip zip file dos2unix gdb \
 && rm -rf /var/lib/apt/lists/*

# Optional: dependencies for the existing Linux desktop build, so the GLES2
# renderer and new SDL drivers can be compiled and tested off-device first.
RUN if [ "$DESKTOP_DEPS" = "true" ]; then \
      apt-get update && apt-get install -y --no-install-recommends \
        libgtk-3-dev libasound2-dev libpulse-dev \
        libx11-dev libxrandr-dev libxtst-dev libxinerama-dev libxext-dev \
        libgl-dev libglu1-mesa-dev libgles-dev libegl-dev \
        libudev-dev mesa-utils \
      && rm -rf /var/lib/apt/lists/*; \
    fi

# Android SDK + NDK
RUN mkdir -p $ANDROID_HOME/cmdline-tools \
 && curl -fsSL https://dl.google.com/android/repository/commandlinetools-linux-${CMDLINE_TOOLS}_latest.zip -o /tmp/clt.zip \
 && unzip -q /tmp/clt.zip -d /tmp && mv /tmp/cmdline-tools $ANDROID_HOME/cmdline-tools/latest && rm /tmp/clt.zip \
 && yes | sdkmanager --licenses > /dev/null \
 && sdkmanager "platform-tools" "platforms;android-${ANDROID_API}" \
      "build-tools;${BUILD_TOOLS}" "ndk;${NDK}" "cmake;${SDK_CMAKE}" \
 && chown -R vscode:vscode $ANDROID_HOME
