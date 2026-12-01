import java.util.zip.ZipEntry
import java.util.zip.ZipFile

plugins {
    id("com.android.application")
}

// The StepMania source tree (this project lives in <root>/android).
val smRoot: File = rootProject.projectDir.parentFile

val smAbis = (findProperty("smAbis") as String? ?: "arm64-v8a,armeabi-v7a,x86_64,x86")
    .split(",").map { it.trim() }.filter { it.isNotEmpty() }
val smWithFfmpeg = (findProperty("smWithFfmpeg") as String? ?: "true").toBoolean()
// Package already-built libraries instead of running CMake: a directory laid
// out as <dir>/<abi>/libStepMania.so. CI builds each ABI in parallel, then
// assembles the universal APK from their outputs this way.
val smPrebuiltJniLibs: File? = (findProperty("smPrebuiltJniLibs") as String?)?.let { file(it) }
val buildNative = smPrebuiltJniLibs == null
val hasCcache = System.getenv("PATH").orEmpty().split(File.pathSeparator)
    .any { File(it, "ccache").canExecute() }

// Keep outputs under <root>/Build (gitignored, and a fast Docker volume in the
// devcontainer) rather than next to the sources.
layout.buildDirectory.set(smRoot.resolve("Build/android/app"))

android {
    namespace = "org.stepmania.stepmania"
    compileSdk = 35
    ndkVersion = "27.2.12479018"

    defaultConfig {
        applicationId = "org.stepmania.stepmania"
        minSdk = 26          // AAudio
        targetSdk = 35
        versionCode = 1
        versionName = "5.1.0"

        ndk {
            abiFilters += smAbis
        }

        if (buildNative) externalNativeBuild {
            cmake {
                targets += "StepMania"
                arguments += listOf(
                    "-DANDROID_STL=c++_static",
                    "-DWITH_FFMPEG=" + (if (smWithFfmpeg) "ON" else "OFF"),
                    "-DWITH_FFMPEG_JOBS=" + Runtime.getRuntime().availableProcessors(),
                )
                if (hasCcache) {
                    arguments += listOf(
                        "-DCMAKE_C_COMPILER_LAUNCHER=ccache",
                        "-DCMAKE_CXX_COMPILER_LAUNCHER=ccache",
                    )
                }
            }
        }
    }

    buildTypes {
        debug {
            // An unoptimized StepMania can't keep up with gameplay; debug
            // builds still get symbols for ndk-stack/lldb.
            if (buildNative) externalNativeBuild {
                cmake {
                    arguments += "-DCMAKE_BUILD_TYPE=RelWithDebInfo"
                }
            }
        }
        release {
            isMinifyEnabled = false
        }
    }

    if (buildNative) externalNativeBuild {
        cmake {
            path = file("../../CMakeLists.txt")
            version = "3.22.1"
            buildStagingDirectory = smRoot.resolve("Build/android/cxx")
        }
    }

    androidResources {
        // The game reads its data straight out of the APK (an "apk" mount in
        // ArchHooks_Android), so store everything uncompressed: seeking in a
        // stored file is just a seek, where a deflated one must be re-inflated.
        // An empty extension matches every file.
        noCompress += ""
        // The default pattern also drops "<dir>_*", which would lose
        // Themes/_fallback and the noteskins' "_..." files.
        ignoreAssetsPattern = "!.svn:!.git:!.ds_store:!*.scc:.*:!CVS:!thumbs.db:!picasa.ini:!*~"
    }

    if (!buildNative) {
        sourceSets.getByName("main").jniLibs.srcDir(smPrebuiltJniLibs!!)
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

// Themes, NoteSkins, Data, etc. go into the APK's assets as they are laid out
// in the source tree; the game mounts assets/ as its read-only base.
val gameDataDirs = listOf(
    "Announcers", "BGAnimations", "BackgroundEffects", "BackgroundTransitions",
    "Characters", "Courses", "Data", "NoteSkins", "Scripts", "Songs", "Themes",
)

val stageGameData = tasks.register<Sync>("stageGameData") {
    description = "Copies StepMania's game data into a generated assets folder."
    from(smRoot) {
        gameDataDirs.forEach { include("$it/**") }
        exclude("**/.DS_Store", "**/Thumbs.db", "**/desktop.ini")
    }
    into(layout.buildDirectory.dir("generated/smAssets"))
    includeEmptyDirs = false
}

android.sourceSets.getByName("main").assets.srcDir(stageGameData)
tasks.matching { it.name.startsWith("merge") && it.name.endsWith("Assets") }.configureEach {
    dependsOn(stageGameData)
}
// Lint scans asset sources too.
tasks.matching { it.name.startsWith("lintVital") || it.name.contains("Lint") }.configureEach {
    mustRunAfter(stageGameData)
}

// The game seeks around in its data as if it were plain files, so make sure
// packaging kept every asset stored (uncompressed) and kept the "_" names.
tasks.matching { it.name.matches(Regex("package(Debug|Release)")) }.configureEach {
    val apks = outputs.files.asFileTree.matching { include("*.apk") }
    doLast {
        apks.files.forEach { apk ->
            ZipFile(apk).use { zip ->
                val assets = zip.entries().asSequence()
                    .filter { it.name.startsWith("assets/") && !it.isDirectory }.toList()
                val deflated = assets.filter { it.method != ZipEntry.STORED }
                check(deflated.isEmpty()) {
                    "${apk.name}: ${deflated.size} game data files are compressed, e.g. ${deflated.first().name}"
                }
                check(zip.getEntry("assets/Themes/_fallback/metrics.ini") != null) {
                    "${apk.name}: Themes/_fallback is missing from the assets"
                }
                logger.lifecycle("${apk.name}: ${assets.size} game data files, all stored uncompressed")
            }
        }
    }
}
