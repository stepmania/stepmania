#ifndef LOW_LEVEL_WINDOW_ANDROID_H
#define LOW_LEVEL_WINDOW_ANDROID_H

#include "LowLevelWindow.h"
#include "RageDisplay.h"
#include "archutils/Android/AndroidGlue.h"

#include <EGL/egl.h>

/* EGL window on the NativeActivity's ANativeWindow.  The GL context outlives
 * the window: when the app is backgrounded only the surface is destroyed, so
 * textures survive a pause/resume. */
class LowLevelWindow_Android: public LowLevelWindow, public AndroidGlue::WindowListener
{
public:
	LowLevelWindow_Android();
	~LowLevelWindow_Android();

	void *GetProcAddress( RString s );
	RString TryVideoMode( const VideoModeParams &p, bool &bNewDeviceOut );
	void GetDisplaySpecs( DisplaySpecs &out ) const;
	void LogDebugInformation() const;

	void SwapBuffers();
	void Update();

	const ActualVideoModeParams GetActualVideoModeParams() const;

	// AndroidGlue::WindowListener
	void OnWindowCreated( ANativeWindow *pWindow );
	void OnWindowDestroyed();
	void OnWindowResized();

	int GetGLESMajorVersion() const { return m_iGLESMajorVersion; }

private:
	bool CreateSurface();
	void DestroySurface();
	void ApplyBufferGeometry();

	EGLDisplay m_Display;
	EGLConfig m_Config;
	EGLContext m_Context;
	EGLSurface m_Surface;
	ANativeWindow *m_pWindow;
	int m_iGLESMajorVersion;
	int m_iNativeWidth = 0, m_iNativeHeight = 0;
	int m_iBufferWidth = 0, m_iBufferHeight = 0;

	VideoModeParams m_RequestedParams;
};

#ifdef ARCH_LOW_LEVEL_WINDOW
#error "More than one LowLevelWindow selected!"
#endif
#define ARCH_LOW_LEVEL_WINDOW LowLevelWindow_Android

#endif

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
