#include "global.h"
#include "StepMania.h"
#include "AndroidGlue.h"

#include <android_native_app_glue.h>
#include <android/log.h>
#include <pthread.h>
#include <unistd.h>
#include <cstdio>
#include <string>

#define LOG_TAG "StepMania"

/* Android discards stdout/stderr.  Pipe them to logcat so RageLog's console
 * output (and any library chatter) shows up in `adb logcat -s StepMania`. */
static int g_StdioPipe[2];

static void *StdioToLogcatThread( void * )
{
	char buf[1024];
	std::string sLine;
	ssize_t n;
	while( (n = read(g_StdioPipe[0], buf, sizeof(buf))) > 0 )
	{
		sLine.append( buf, n );
		std::size_t pos;
		while( (pos = sLine.find('\n')) != std::string::npos )
		{
			__android_log_write( ANDROID_LOG_INFO, LOG_TAG, sLine.substr(0, pos).c_str() );
			sLine.erase( 0, pos + 1 );
		}
	}
	return nullptr;
}

static void RedirectStdioToLogcat()
{
	setvbuf( stdout, nullptr, _IOLBF, 0 );
	setvbuf( stderr, nullptr, _IONBF, 0 );
	if( pipe(g_StdioPipe) != 0 )
		return;
	dup2( g_StdioPipe[1], STDOUT_FILENO );
	dup2( g_StdioPipe[1], STDERR_FILENO );

	pthread_t thread;
	if( pthread_create(&thread, nullptr, StdioToLogcatThread, nullptr) == 0 )
		pthread_detach( thread );
}

void android_main( android_app *pApp )
{
	RedirectStdioToLogcat();
	AndroidGlue::Init( pApp );

	/* Without storage access the activity bounces to the launcher, which
	 * explains; let this thread end quietly (exiting would kill the launcher). */
	if( !AndroidGlue::CallActivityBoolMethod("isStorageReady") )
	{
		__android_log_print( ANDROID_LOG_INFO, LOG_TAG, "No storage access; not starting" );
		while( !AndroidGlue::IsDestroyRequested() )
		{
			AndroidGlue::PumpEvents( false );
			usleep( 50000 );
		}
		return;
	}

	/* The game data is read in place from the APK (see ArchHooks_Android). */
	const std::string sApk = AndroidGlue::GetApkPath();
	__android_log_print( ANDROID_LOG_INFO, LOG_TAG, "Game data: %s", sApk.c_str() );
	__android_log_print( ANDROID_LOG_INFO, LOG_TAG, "User data: %s", AndroidGlue::GetUserDataPath().c_str() );
	const std::string sApkDir = sApk.substr( 0, sApk.rfind('/') );
	if( sApk.empty() || access(sApk.c_str(), R_OK) != 0 || chdir(sApkDir.c_str()) != 0 )
	{
		__android_log_print( ANDROID_LOG_FATAL, LOG_TAG, "Can't read the APK" );
		AndroidGlue::Finish();
		_exit( 1 );
	}

	/* Wait for the window before starting: the theme lays out for its
	 * aspect ratio long before the display is opened. */
	if( !AndroidGlue::WaitForWindow() )
		_exit( 0 );

	/* RageFileManager derives the program directory from argv[0]. */
	std::string sArgv0 = sApkDir + "/stepmania";
	char *argv[] = { &sArgv0[0], nullptr };
	int iRet = sm_main( 1, argv );
	__android_log_print( ANDROID_LOG_INFO, LOG_TAG, "sm_main returned %d", iRet );

	/* StepMania's globals aren't designed to be initialized twice in one
	 * process, so finish the activity and end the process instead of
	 * returning to an idle native_app_glue thread. */
	AndroidGlue::Finish();
	for( int i = 0; i < 50 && !AndroidGlue::IsDestroyRequested(); ++i )
	{
		AndroidGlue::PumpEvents( false );
		usleep( 20000 );
	}
	fflush( stdout );
	_exit( iRet );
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
