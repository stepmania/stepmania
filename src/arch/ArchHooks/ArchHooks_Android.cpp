#include "global.h"
#include "ArchHooks_Android.h"
#include "RageFileManager.h"
#include "RageFileDriverDirect.h"
#include "RageFileDriverZip.h"
#include "RageLog.h"
#include "RageUtil.h"
#include "RageThreads.h"
#include "archutils/Android/AndroidGlue.h"

#include <android/api-level.h>
#include <android/native_window.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <cstring>
#include <ctime>

#if defined(HAVE_FFMPEG)
extern "C"
{
	#include <libavcodec/avcodec.h>
}
#endif

/* Folders created in the user data directory, so that someone browsing the
 * SD card sees where songs, themes and so on belong. */
static const char *const g_asUserFolders[] =
{
	"Announcers", "BGAnimations", "BackgroundEffects", "BackgroundTransitions",
	"CDTitles", "Characters", "Courses", "Downloads", "Logs", "NoteSkins",
	"Packages", "Save", "Screenshots", "Songs", "RandomMovies", "Themes",
};

/* "apk" mounts: the game data is stored under assets/ in the APK, which is a
 * zip. Files the build stores uncompressed (all of them, normally) are read
 * straight from the APK at their offset; compressed ones, e.g. from an APK
 * repacked by hand, still work through RageFileDriverZip's inflater. */
static struct FileDriverEntry_APK: public FileDriverEntry
{
	FileDriverEntry_APK(): FileDriverEntry( "APK" ) { }
	RageFileDriver *Create( const RString &sApkPath ) const
	{
		RageFileDriverZip *pZip = new RageFileDriverZip;
		int iErr = 0;
		RageFileBasic *pFile = OpenOSFileForReading( sApkPath, iErr );
		if( pFile == nullptr )
		{
			LOG->Warn( "Couldn't open %s: %s", sApkPath.c_str(), strerror(iErr) );
			return pZip; // mounts as empty
		}
		pZip->DeleteFileWhenFinished();
		pZip->SetPathPrefix( "assets/" );
		pZip->Load( pFile );
		return pZip;
	}
} const g_RegisterApkDriver;

void ArchHooks_Android::Init()
{
	/* Leave fatal signals alone: Android's debuggerd writes a tombstone with a
	 * symbolized backtrace, which is more useful than our crash handler. */
	RageThread::SetSupportsTLS( true );
}

static RString GetSystemProperty( const char *szName )
{
	char buf[PROP_VALUE_MAX] = "";
	__system_property_get( szName, buf );
	return buf;
}

void ArchHooks_Android::DumpDebugInfo()
{
	LOG->Info( "Device: %s %s (%s)", GetSystemProperty("ro.product.manufacturer").c_str(),
		GetSystemProperty("ro.product.model").c_str(), GetSystemProperty("ro.product.cpu.abi").c_str() );
	LOG->Info( "OS: Android %s (API %d)", GetSystemProperty("ro.build.version.release").c_str(),
		android_get_device_api_level() );
	LOG->Info( "Game data: %s (assets/)", AndroidGlue::GetApkPath().c_str() );
	LOG->Info( "User data: %s", AndroidGlue::GetUserDataPath().c_str() );
#if defined(HAVE_FFMPEG)
	LOG->Info( "libavcodec: %#x (%u)", avcodec_version(), avcodec_version() );
#endif
}

float ArchHooks_Android::GetDisplayAspectRatio()
{
	ANativeWindow *pWindow = AndroidGlue::GetWindow();
	if( pWindow == nullptr )
		return 16.0f/9;
	int w = ANativeWindow_getWidth( pWindow );
	int h = ANativeWindow_getHeight( pWindow );
	if( w <= 0 || h <= 0 )
		return 16.0f/9;
	return float(w) / h;
}

bool ArchHooks_Android::GoToURL( RString sUrl )
{
	return AndroidGlue::OpenURL( sUrl );
}

RString ArchHooks_Android::GetClipboard()
{
	return AndroidGlue::GetClipboardText();
}

std::int64_t ArchHooks::GetMicrosecondsSinceStart( bool /* bAccurate */ )
{
	timespec ts;
	clock_gettime( CLOCK_MONOTONIC, &ts );
	return std::int64_t(ts.tv_sec) * 1000000 + std::int64_t(ts.tv_nsec) / 1000;
}

RString ArchHooks::GetPreferredLanguage()
{
	/* Java gives a BCP 47 tag such as "en-US" or "zh-Hant-TW". */
	RString sTag = AndroidGlue::GetPreferredLanguage();
	if( sTag.empty() )
		return "en";

	std::vector<RString> asParts;
	split( sTag, "-", asParts );
	RString sLang = asParts[0];
	if( sLang == "zh" )
	{
		bool bTraditional = sTag.find("Hant") != RString::npos
			|| sTag.find("TW") != RString::npos || sTag.find("HK") != RString::npos;
		return bTraditional ? "zh-Hant" : "zh-Hans";
	}
	return sLang;
}

void ArchHooks::MountInitialFilesystems( const RString & /* sDirOfExecutable */ )
{
	/* Themes, NoteSkins, Data etc., read in place from the APK's assets. */
	FILEMAN->Mount( "apk", AndroidGlue::GetApkPath(), "/" );
}

void ArchHooks::MountUserFilesystems( const RString & /* sDirOfExecutable */ )
{
	/* The user data directory on shared storage (normally /sdcard/StepMania)
	 * overlays the game data, just like ~/.stepmania-5.1 does on Linux. */
	const RString sUserDataPath = AndroidGlue::GetUserDataPath();
	mkdir( sUserDataPath.c_str(), 0775 );
	for( const char *szFolder : g_asUserFolders )
	{
		const RString sPath = sUserDataPath + "/" + szFolder;
		mkdir( sPath.c_str(), 0775 );
		FILEMAN->Mount( "dir", sPath, RString("/") + szFolder );
	}

	/* Keep the song cache off shared storage: it's large, rebuilt on demand,
	 * and FUSE-backed /sdcard is slow for many small files. */
	const RString sCache = AndroidGlue::CallActivityStringMethod( "getStepManiaCachePath" );
	if( !sCache.empty() )
		FILEMAN->Mount( "dir", sCache, "/Cache" );
}

/*
 * (c) 2026 StepMania team
 * All rights reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, and/or sell copies of the Software, and to permit persons to
 * whom the Software is furnished to do so, provided that the above
 * copyright notice(s) and this permission notice appear in all copies of
 * the Software and that both the above copyright notice(s) and this
 * permission notice appear in supporting documentation.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
 * THIRD PARTY RIGHTS. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS
 * INCLUDED IN THIS NOTICE BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT
 * OR CONSEQUENTIAL DAMAGES, OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS
 * OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR
 * OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
 * PERFORMANCE OF THIS SOFTWARE.
 */
