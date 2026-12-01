#include "global.h"
#include "LowLevelWindow_Android.h"
#include "DisplaySpec.h"
#include "PrefsManager.h"
#include "RageLog.h"
#include "RageUtil.h"

#include <android/native_window.h>
#include <cmath>
#include <set>

namespace
{
	const char *EGLErrorString()
	{
		switch( eglGetError() )
		{
		case EGL_SUCCESS: return "EGL_SUCCESS";
		case EGL_NOT_INITIALIZED: return "EGL_NOT_INITIALIZED";
		case EGL_BAD_ACCESS: return "EGL_BAD_ACCESS";
		case EGL_BAD_ALLOC: return "EGL_BAD_ALLOC";
		case EGL_BAD_ATTRIBUTE: return "EGL_BAD_ATTRIBUTE";
		case EGL_BAD_CONFIG: return "EGL_BAD_CONFIG";
		case EGL_BAD_CONTEXT: return "EGL_BAD_CONTEXT";
		case EGL_BAD_CURRENT_SURFACE: return "EGL_BAD_CURRENT_SURFACE";
		case EGL_BAD_DISPLAY: return "EGL_BAD_DISPLAY";
		case EGL_BAD_MATCH: return "EGL_BAD_MATCH";
		case EGL_BAD_NATIVE_PIXMAP: return "EGL_BAD_NATIVE_PIXMAP";
		case EGL_BAD_NATIVE_WINDOW: return "EGL_BAD_NATIVE_WINDOW";
		case EGL_BAD_PARAMETER: return "EGL_BAD_PARAMETER";
		case EGL_BAD_SURFACE: return "EGL_BAD_SURFACE";
		case EGL_CONTEXT_LOST: return "EGL_CONTEXT_LOST";
		default: return "unknown EGL error";
		}
	}

	/* ES3 is a superset of ES2 and gives us unsized formats, NPOT mipmaps and
	 * more; the renderer only requires ES2. */
	const EGLint EGL_OPENGL_ES3_BIT_ = 0x0040;
}

LowLevelWindow_Android::LowLevelWindow_Android():
	m_Display(EGL_NO_DISPLAY), m_Config(nullptr), m_Context(EGL_NO_CONTEXT),
	m_Surface(EGL_NO_SURFACE), m_pWindow(nullptr), m_iGLESMajorVersion(0)
{
	AndroidGlue::SetWindowListener( this );
	m_pWindow = AndroidGlue::GetWindow();
}

LowLevelWindow_Android::~LowLevelWindow_Android()
{
	AndroidGlue::SetWindowListener( nullptr );
	if( m_Display == EGL_NO_DISPLAY )
		return;
	eglMakeCurrent( m_Display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT );
	DestroySurface();
	if( m_Context != EGL_NO_CONTEXT )
		eglDestroyContext( m_Display, m_Context );
	eglTerminate( m_Display );
}

void *LowLevelWindow_Android::GetProcAddress( RString s )
{
	return reinterpret_cast<void*>( eglGetProcAddress(s.c_str()) );
}

RString LowLevelWindow_Android::TryVideoMode( const VideoModeParams &p, bool &bNewDeviceOut )
{
	bNewDeviceOut = false;
	m_RequestedParams = p;

	// Android apps are always fullscreen; keep the preference (which the
	// options screens' resolution lists depend on) consistent with that.
	if( PREFSMAN && PREFSMAN->m_bWindowed.Get() )
		PREFSMAN->m_bWindowed.Set( false );

	if( !AndroidGlue::WaitForWindow() )
		return "The application is shutting down";
	m_pWindow = AndroidGlue::GetWindow();

	if( m_Display == EGL_NO_DISPLAY )
	{
		m_Display = eglGetDisplay( EGL_DEFAULT_DISPLAY );
		if( m_Display == EGL_NO_DISPLAY || !eglInitialize(m_Display, nullptr, nullptr) )
			return ssprintf( "eglInitialize failed: %s", EGLErrorString() );
	}

	if( m_Context == EGL_NO_CONTEXT )
	{
		// Prefer 8-bit RGB; 565 is accepted as a fallback.  We always need a
		// depth buffer for 3D noteskins and models.
		for( int iMajor = 3; iMajor >= 2 && m_Context == EGL_NO_CONTEXT; --iMajor )
		{
			const EGLint aConfigAttribs[] = {
				EGL_RENDERABLE_TYPE, iMajor == 3 ? EGL_OPENGL_ES3_BIT_ : EGL_OPENGL_ES2_BIT,
				EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
				EGL_RED_SIZE, 5, EGL_GREEN_SIZE, 6, EGL_BLUE_SIZE, 5,
				EGL_DEPTH_SIZE, 16,
				EGL_NONE
			};
			EGLConfig aConfigs[64];
			EGLint iNumConfigs = 0;
			if( !eglChooseConfig(m_Display, aConfigAttribs, aConfigs, 64, &iNumConfigs) || iNumConfigs == 0 )
				continue;

			// eglChooseConfig sorts deeper color first; take the first 8-bit
			// RGB config with the smallest acceptable depth/stencil.
			m_Config = aConfigs[0];
			for( int i = 0; i < iNumConfigs; ++i )
			{
				EGLint r, g, b, d;
				eglGetConfigAttrib( m_Display, aConfigs[i], EGL_RED_SIZE, &r );
				eglGetConfigAttrib( m_Display, aConfigs[i], EGL_GREEN_SIZE, &g );
				eglGetConfigAttrib( m_Display, aConfigs[i], EGL_BLUE_SIZE, &b );
				eglGetConfigAttrib( m_Display, aConfigs[i], EGL_DEPTH_SIZE, &d );
				if( r == 8 && g == 8 && b == 8 && d >= 16 )
				{
					m_Config = aConfigs[i];
					break;
				}
			}

			const EGLint aContextAttribs[] = { EGL_CONTEXT_CLIENT_VERSION, iMajor, EGL_NONE };
			m_Context = eglCreateContext( m_Display, m_Config, EGL_NO_CONTEXT, aContextAttribs );
			if( m_Context != EGL_NO_CONTEXT )
				m_iGLESMajorVersion = iMajor;
		}
		if( m_Context == EGL_NO_CONTEXT )
			return ssprintf( "Couldn't create an OpenGL ES context: %s", EGLErrorString() );
		bNewDeviceOut = true;
	}

	DestroySurface();
	if( !CreateSurface() )
		return ssprintf( "Couldn't create the EGL window surface: %s", EGLErrorString() );

	return RString();
}

/* The render buffer always has the window's shape, at the preferred height
 * (e.g. 720) or the window's height if smaller; the compositor scales it to
 * the window.  Phones are often 1440p+, which would be needlessly expensive
 * to fill every frame. */
void LowLevelWindow_Android::ApplyBufferGeometry()
{
	EGLint iFormat = 0;
	eglGetConfigAttrib( m_Display, m_Config, EGL_NATIVE_VISUAL_ID, &iFormat );

	// Reset to the native size first so the query below returns the window size.
	ANativeWindow_setBuffersGeometry( m_pWindow, 0, 0, iFormat );
	m_iNativeWidth = ANativeWindow_getWidth( m_pWindow );
	m_iNativeHeight = ANativeWindow_getHeight( m_pWindow );
	const float fWindowAspect = m_iNativeHeight > 0 ? float(m_iNativeWidth) / m_iNativeHeight : 16.0f/9;

	int iBufferHeight = m_iNativeHeight;
	if( m_RequestedParams.height > 0 && m_RequestedParams.height < m_iNativeHeight )
		iBufferHeight = m_RequestedParams.height;
	const int iBufferWidth = std::lrint( iBufferHeight * fWindowAspect );

	if( iBufferWidth != m_iNativeWidth || iBufferHeight != m_iNativeHeight )
		ANativeWindow_setBuffersGeometry( m_pWindow, iBufferWidth, iBufferHeight, iFormat );

	m_iBufferWidth = iBufferWidth;
	m_iBufferHeight = iBufferHeight;
	GetActualVideoModeParams();	// updates the sizes in AndroidGlue and logs
}

/* The game draws into a centered rectangle of the buffer with the aspect
 * ratio the theme laid out for (see ScreenDimensions::ReloadScreenDimensions).
 * Normally that's the whole buffer; if the window changes shape mid-session
 * (freeform windows, split screen, foldables) the game is letterboxed rather
 * than stretched or cropped until the layout is next recomputed.  Re-laying
 * out immediately would mean reloading the theme, which returns to the title
 * screen, even in the middle of a song. */
const ActualVideoModeParams LowLevelWindow_Android::GetActualVideoModeParams() const
{
	const float fLayoutAspect = PREFSMAN ? PREFSMAN->m_fDisplayAspectRatio.Get() : 16.0f/9;
	const float fBufferAspect = m_iBufferHeight > 0 ? float(m_iBufferWidth) / m_iBufferHeight : fLayoutAspect;

	int iContentWidth = m_iBufferWidth, iContentHeight = m_iBufferHeight;
	if( fLayoutAspect > fBufferAspect + 0.001f )
		iContentHeight = std::lrint( m_iBufferWidth / fLayoutAspect );
	else if( fLayoutAspect < fBufferAspect - 0.001f )
		iContentWidth = std::lrint( m_iBufferHeight * fLayoutAspect );

	VideoModeParams params = m_RequestedParams;
	params.windowed = false;
	params.width = iContentWidth;
	params.height = iContentHeight;
	params.rate = 60;
	params.fDisplayAspectRatio = fLayoutAspect;

	AndroidGlue::SetWindowSizes( m_iNativeWidth, m_iNativeHeight, m_iBufferWidth, m_iBufferHeight, iContentWidth, iContentHeight );

	static int s_iLogged[4] = { 0, 0, 0, 0 };
	if( s_iLogged[0] != m_iNativeWidth || s_iLogged[1] != m_iNativeHeight || s_iLogged[2] != iContentWidth || s_iLogged[3] != iContentHeight )
	{
		LOG->Info( "Android window %dx%d, buffer %dx%d, game area %dx%d", m_iNativeWidth, m_iNativeHeight,
			m_iBufferWidth, m_iBufferHeight, iContentWidth, iContentHeight );
		s_iLogged[0] = m_iNativeWidth; s_iLogged[1] = m_iNativeHeight; s_iLogged[2] = iContentWidth; s_iLogged[3] = iContentHeight;
	}

	// windowWidth/Height is the whole buffer; the renderer centers the
	// width x height game area in it.
	return ActualVideoModeParams( params, m_iBufferWidth, m_iBufferHeight, false );
}

bool LowLevelWindow_Android::CreateSurface()
{
	if( m_pWindow == nullptr || m_Context == EGL_NO_CONTEXT )
		return false;

	ApplyBufferGeometry();

	m_Surface = eglCreateWindowSurface( m_Display, m_Config, m_pWindow, nullptr );
	if( m_Surface == EGL_NO_SURFACE )
		return false;
	if( !eglMakeCurrent(m_Display, m_Surface, m_Surface, m_Context) )
	{
		LOG->Warn( "eglMakeCurrent failed: %s", EGLErrorString() );
		return false;
	}
	eglSwapInterval( m_Display, m_RequestedParams.vsync ? 1 : 0 );
	return true;
}

void LowLevelWindow_Android::DestroySurface()
{
	if( m_Surface == EGL_NO_SURFACE )
		return;
	// Keep the context alive (and current-able) without a surface.
	eglMakeCurrent( m_Display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT );
	eglDestroySurface( m_Display, m_Surface );
	m_Surface = EGL_NO_SURFACE;
}

void LowLevelWindow_Android::OnWindowCreated( ANativeWindow *pWindow )
{
	m_pWindow = pWindow;
	if( m_Context != EGL_NO_CONTEXT && m_Surface == EGL_NO_SURFACE )
	{
		if( !CreateSurface() )
			LOG->Warn( "Couldn't recreate the EGL surface: %s", EGLErrorString() );
	}
}

void LowLevelWindow_Android::OnWindowDestroyed()
{
	DestroySurface();
	m_pWindow = nullptr;
}

void LowLevelWindow_Android::OnWindowResized()
{
	if( m_pWindow == nullptr || m_Surface == EGL_NO_SURFACE )
		return;
	ApplyBufferGeometry();
}

void LowLevelWindow_Android::SwapBuffers()
{
	if( m_Surface == EGL_NO_SURFACE )
		return;
	if( !eglSwapBuffers(m_Display, m_Surface) )
	{
		EGLint iError = eglGetError();
		if( iError == EGL_BAD_SURFACE || iError == EGL_BAD_NATIVE_WINDOW )
		{
			DestroySurface();
			CreateSurface();
		}
		else if( iError == EGL_CONTEXT_LOST )
		{
			LOG->Warn( "EGL context lost" );
		}
		return;
	}

	/* Something is on screen now, so the Java loading screen can go. */
	static bool s_bShown = false;
	if( !s_bShown )
	{
		s_bShown = true;
		AndroidGlue::HideLoadingScreen();
	}
}

void LowLevelWindow_Android::Update()
{
	// While backgrounded there's nothing to draw; sleep until we're back.
	AndroidGlue::PumpEvents( true );
}

/* There's one display and no real modes, but offering a few render heights
 * makes the Display Resolution option a render resolution setting: lower is
 * faster, higher is sharper.  Widths follow the theme's aspect ratio, which
 * is what the options screen filters modes by. */
void LowLevelWindow_Android::GetDisplaySpecs( DisplaySpecs &out ) const
{
	const int iNativeHeight = m_iNativeHeight > 0 ? m_iNativeHeight : 720;
	const float fAspect = PREFSMAN ? PREFSMAN->m_fDisplayAspectRatio.Get() : 16.0f/9;

	std::set<DisplayMode> modes;
	DisplayMode current = { 0, 0, 60.0 };
	const int aiHeights[] = { iNativeHeight, 2160, 1440, 1080, 900, 720, 540, 480 };
	for( int iHeight : aiHeights )
	{
		if( iHeight > iNativeHeight )
			continue;
		const DisplayMode mode = { static_cast<unsigned>(std::lrint(iHeight * fAspect)), static_cast<unsigned>(iHeight), 60.0 };
		modes.insert( mode );
		if( iHeight == m_iBufferHeight )
			current = mode;
	}
	if( current.height == 0 )
		current = *modes.rbegin();

	const RectI bounds( 0, 0, current.width, current.height );
	out.insert( DisplaySpec("Android", "Android display", modes, current, bounds) );
}

void LowLevelWindow_Android::LogDebugInformation() const
{
	LOG->Info( "EGL vendor: %s", eglQueryString(m_Display, EGL_VENDOR) );
	LOG->Info( "EGL version: %s", eglQueryString(m_Display, EGL_VERSION) );
	LOG->Info( "OpenGL ES context version: %d", m_iGLESMajorVersion );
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
