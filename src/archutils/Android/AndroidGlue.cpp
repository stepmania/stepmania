#include "global.h"
#include "AndroidGlue.h"
#include "arch/ArchHooks/ArchHooks.h"

#include <android_native_app_glue.h>
#include <android/native_window.h>
#include <android/log.h>
#include <pthread.h>

#define LOG_TAG "StepMania"
#define ALOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

namespace
{
	android_app *g_pApp = nullptr;
	ANativeWindow *g_pWindow = nullptr;
	bool g_bDestroyRequested = false;
	bool g_bResumed = false;
	AndroidGlue::InputCallback g_InputCallback = nullptr;
	AndroidGlue::WindowListener *g_pWindowListener = nullptr;
	AndroidGlue::PauseCallback g_PauseCallback = nullptr;

	pthread_key_t g_EnvKey;
	pthread_once_t g_EnvKeyOnce = PTHREAD_ONCE_INIT;

	void DetachThread( void * )
	{
		if( g_pApp != nullptr )
			g_pApp->activity->vm->DetachCurrentThread();
	}

	void MakeEnvKey()
	{
		pthread_key_create( &g_EnvKey, DetachThread );
	}

	void HandleCommand( android_app *pApp, int32_t iCmd )
	{
		switch( iCmd )
		{
		case APP_CMD_INIT_WINDOW:
			ALOGI( "APP_CMD_INIT_WINDOW" );
			g_pWindow = pApp->window;
			if( g_pWindowListener && g_pWindow )
				g_pWindowListener->OnWindowCreated( g_pWindow );
			break;
		case APP_CMD_TERM_WINDOW:
			ALOGI( "APP_CMD_TERM_WINDOW" );
			if( g_pWindowListener )
				g_pWindowListener->OnWindowDestroyed();
			g_pWindow = nullptr;
			break;
		case APP_CMD_WINDOW_RESIZED:
		case APP_CMD_CONFIG_CHANGED:
		case APP_CMD_CONTENT_RECT_CHANGED:
			if( g_pWindowListener && g_pWindow )
				g_pWindowListener->OnWindowResized();
			break;
		case APP_CMD_GAINED_FOCUS:
			if( HOOKS )
				HOOKS->SetHasFocus( true );
			break;
		case APP_CMD_LOST_FOCUS:
			if( HOOKS )
				HOOKS->SetHasFocus( false );
			break;
		case APP_CMD_RESUME:
			g_bResumed = true;
			if( g_PauseCallback )
				g_PauseCallback( false );
			break;
		case APP_CMD_PAUSE:
			g_bResumed = false;
			if( g_PauseCallback )
				g_PauseCallback( true );
			break;
		case APP_CMD_DESTROY:
			ALOGI( "APP_CMD_DESTROY" );
			g_bDestroyRequested = true;
			ArchHooks::SetUserQuit();
			break;
		default:
			break;
		}
	}

	int32_t HandleInput( android_app *, AInputEvent *pEvent )
	{
		if( g_InputCallback == nullptr )
			return 0;
		return g_InputCallback( pEvent ) ? 1 : 0;
	}

	/* Poll the looper once.  iTimeoutMs < 0 blocks. */
	bool PollOnce( int iTimeoutMs )
	{
		int iEvents;
		android_poll_source *pSource = nullptr;
		int iIdent = ALooper_pollOnce( iTimeoutMs, nullptr, &iEvents, reinterpret_cast<void**>(&pSource) );
		if( iIdent < 0 )
			return false;
		if( pSource != nullptr )
			pSource->process( g_pApp, pSource );
		return true;
	}

	jmethodID GetActivityMethod( JNIEnv *env, const char *szName, const char *szSig )
	{
		jclass cls = env->GetObjectClass( AndroidGlue::GetActivity() );
		jmethodID id = env->GetMethodID( cls, szName, szSig );
		env->DeleteLocalRef( cls );
		if( id == nullptr )
		{
			env->ExceptionClear();
			ALOGI( "Missing activity method %s%s", szName, szSig );
		}
		return id;
	}

	std::string JStringToStd( JNIEnv *env, jstring s )
	{
		if( s == nullptr )
			return std::string();
		const char *sz = env->GetStringUTFChars( s, nullptr );
		std::string ret( sz ? sz : "" );
		env->ReleaseStringUTFChars( s, sz );
		env->DeleteLocalRef( s );
		return ret;
	}

	bool CheckException( JNIEnv *env )
	{
		if( !env->ExceptionCheck() )
			return false;
		env->ExceptionDescribe();
		env->ExceptionClear();
		return true;
	}
}

void AndroidGlue::Init( android_app *pApp )
{
	g_pApp = pApp;
	pApp->onAppCmd = HandleCommand;
	pApp->onInputEvent = HandleInput;
}

static AndroidGlue::WindowSizes g_WindowSizes;

void AndroidGlue::SetWindowSizes( int iNativeWidth, int iNativeHeight, int iBufferWidth, int iBufferHeight,
	int iContentWidth, int iContentHeight )
{
	g_WindowSizes.iNativeWidth = iNativeWidth;
	g_WindowSizes.iNativeHeight = iNativeHeight;
	g_WindowSizes.iBufferWidth = iBufferWidth;
	g_WindowSizes.iBufferHeight = iBufferHeight;
	g_WindowSizes.iContentWidth = iContentWidth;
	g_WindowSizes.iContentHeight = iContentHeight;
}

AndroidGlue::WindowSizes AndroidGlue::GetWindowSizes()
{
	return g_WindowSizes;
}

float AndroidGlue::GetWindowAspectRatio()
{
	if( g_pWindow == nullptr )
		return 0;
	/* Once we've set the buffer geometry, ANativeWindow_getWidth reports the
	 * buffer, which has the window's shape anyway. */
	const int w = ANativeWindow_getWidth( g_pWindow );
	const int h = ANativeWindow_getHeight( g_pWindow );
	return (w > 0 && h > 0) ? float(w) / h : 0;
}

android_app *AndroidGlue::GetApp() { return g_pApp; }
ANativeWindow *AndroidGlue::GetWindow() { return g_pWindow; }
bool AndroidGlue::IsDestroyRequested() { return g_bDestroyRequested; }
void AndroidGlue::SetInputCallback( InputCallback cb ) { g_InputCallback = cb; }
void AndroidGlue::SetPauseCallback( PauseCallback cb ) { g_PauseCallback = cb; }

void AndroidGlue::SetWindowListener( WindowListener *pListener )
{
	g_pWindowListener = pListener;
}

void AndroidGlue::PumpEvents( bool bBlockWhileNoWindow )
{
	while( PollOnce(0) )
		;

	if( !bBlockWhileNoWindow )
		return;

	while( g_pWindow == nullptr && !g_bDestroyRequested )
		PollOnce( -1 );
}

bool AndroidGlue::WaitForWindow()
{
	while( g_pWindow == nullptr && !g_bDestroyRequested )
		PollOnce( -1 );
	return g_pWindow != nullptr;
}

JNIEnv *AndroidGlue::GetEnv()
{
	pthread_once( &g_EnvKeyOnce, MakeEnvKey );
	JNIEnv *env = static_cast<JNIEnv*>( pthread_getspecific(g_EnvKey) );
	if( env != nullptr )
		return env;

	g_pApp->activity->vm->AttachCurrentThread( &env, nullptr );
	pthread_setspecific( g_EnvKey, env );
	return env;
}

JavaVM *AndroidGlue::GetJavaVM()
{
	return g_pApp->activity->vm;
}

jobject AndroidGlue::GetActivity()
{
	return g_pApp->activity->clazz;
}

std::string AndroidGlue::CallActivityStringMethod( const char *szMethod )
{
	JNIEnv *env = GetEnv();
	jmethodID id = GetActivityMethod( env, szMethod, "()Ljava/lang/String;" );
	if( id == nullptr )
		return std::string();
	jstring s = static_cast<jstring>( env->CallObjectMethod(GetActivity(), id) );
	if( CheckException(env) )
		return std::string();
	return JStringToStd( env, s );
}

bool AndroidGlue::CallActivityBoolMethod( const char *szMethod )
{
	JNIEnv *env = GetEnv();
	jmethodID id = GetActivityMethod( env, szMethod, "()Z" );
	if( id == nullptr )
		return false;
	jboolean b = env->CallBooleanMethod( GetActivity(), id );
	if( CheckException(env) )
		return false;
	return b;
}

std::string AndroidGlue::GetApkPath()
{
	return CallActivityStringMethod( "getApkPath" );
}

std::string AndroidGlue::GetUserDataPath()
{
	return CallActivityStringMethod( "getUserDataPath" );
}

std::string AndroidGlue::GetPreferredLanguage()
{
	return CallActivityStringMethod( "getPreferredLanguage" );
}

std::string AndroidGlue::GetClipboardText()
{
	return CallActivityStringMethod( "getClipboardText" );
}

std::vector<int> AndroidGlue::GetGameControllerDeviceIds()
{
	std::vector<int> ret;
	JNIEnv *env = GetEnv();
	jmethodID id = GetActivityMethod( env, "getGameControllerDeviceIds", "()[I" );
	if( id == nullptr )
		return ret;
	jintArray arr = static_cast<jintArray>( env->CallObjectMethod(GetActivity(), id) );
	if( CheckException(env) || arr == nullptr )
		return ret;
	jsize n = env->GetArrayLength( arr );
	ret.resize( n );
	if( n > 0 )
		env->GetIntArrayRegion( arr, 0, n, reinterpret_cast<jint*>(ret.data()) );
	env->DeleteLocalRef( arr );
	return ret;
}

static std::string CallIntToString( const char *szMethod, int iArg )
{
	JNIEnv *env = AndroidGlue::GetEnv();
	jmethodID id = GetActivityMethod( env, szMethod, "(I)Ljava/lang/String;" );
	if( id == nullptr )
		return std::string();
	jstring s = static_cast<jstring>( env->CallObjectMethod(AndroidGlue::GetActivity(), id, iArg) );
	if( CheckException(env) )
		return std::string();
	return JStringToStd( env, s );
}

std::string AndroidGlue::GetInputDeviceName( int iDeviceId )
{
	return CallIntToString( "getInputDeviceName", iDeviceId );
}

std::string AndroidGlue::GetInputDeviceDescriptor( int iDeviceId )
{
	return CallIntToString( "getInputDeviceDescriptor", iDeviceId );
}

std::string AndroidGlue::DescribeInputDevice( int iDeviceId )
{
	return CallIntToString( "describeInputDevice", iDeviceId );
}

bool AndroidGlue::IsStandardGamepad( int iDeviceId )
{
	JNIEnv *env = GetEnv();
	jmethodID id = GetActivityMethod( env, "isStandardGamepad", "(I)Z" );
	if( id == nullptr )
		return false;
	jboolean b = env->CallBooleanMethod( GetActivity(), id, iDeviceId );
	if( CheckException(env) )
		return false;
	return b;
}

void AndroidGlue::SetLoadingStatus( const std::string &sText, int iProgress, int iTotal )
{
	JNIEnv *env = GetEnv();
	jmethodID id = GetActivityMethod( env, "setLoadingStatus", "([BII)V" );
	if( id == nullptr )
		return;
	/* Bytes, not NewStringUTF: song names needn't be valid modified UTF-8,
	 * and CheckJNI aborts on those.  Java decodes leniently. */
	jbyteArray bytes = env->NewByteArray( sText.size() );
	env->SetByteArrayRegion( bytes, 0, sText.size(), reinterpret_cast<const jbyte*>(sText.data()) );
	env->CallVoidMethod( GetActivity(), id, bytes, iProgress, iTotal );
	env->DeleteLocalRef( bytes );
	CheckException( env );
}

void AndroidGlue::HideLoadingScreen()
{
	JNIEnv *env = GetEnv();
	jmethodID id = GetActivityMethod( env, "hideLoadingScreen", "()V" );
	if( id == nullptr )
		return;
	env->CallVoidMethod( GetActivity(), id );
	CheckException( env );
}

bool AndroidGlue::OpenURL( const std::string &sUrl )
{
	JNIEnv *env = GetEnv();
	jmethodID id = GetActivityMethod( env, "openUrl", "(Ljava/lang/String;)Z" );
	if( id == nullptr )
		return false;
	jstring s = env->NewStringUTF( sUrl.c_str() );
	jboolean b = env->CallBooleanMethod( GetActivity(), id, s );
	env->DeleteLocalRef( s );
	if( CheckException(env) )
		return false;
	return b;
}

void AndroidGlue::Finish()
{
	if( g_pApp && !g_bDestroyRequested )
		ANativeActivity_finish( g_pApp->activity );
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
