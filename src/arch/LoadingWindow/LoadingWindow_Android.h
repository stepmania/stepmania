#ifndef LOADING_WINDOW_ANDROID_H
#define LOADING_WINDOW_ANDROID_H

#include "LoadingWindow.h"
#include "RageTimer.h"
#include "archutils/Android/AndroidGlue.h"

/* Startup work (loading songs above all) runs on the game thread before the
 * main loop, so nothing would process Android's events: input then times out
 * after 5 seconds ("isn't responding"), and lifecycle callbacks such as
 * onPause block Android's UI thread until the game thread gets to them.
 * Progress updates come often (once per song), so handle events there.
 *
 * Progress is shown by the Java loading screen over the game window (see
 * StepManiaActivity), which stays up until the renderer draws a frame. */
class LoadingWindow_Android: public LoadingWindow
{
public:
	LoadingWindow_Android() { m_progress = 0; m_totalWork = 0; m_indeterminate = true; }

	void SetText( RString sText ) { m_sText = sText; Update(); }
	void SetProgress( const int progress ) { LoadingWindow::SetProgress( progress ); Update(); }
	void SetTotalWork( const int totalWork ) { LoadingWindow::SetTotalWork( totalWork ); Update(); }
	void SetIndeterminate( bool indeterminate ) { LoadingWindow::SetIndeterminate( indeterminate ); Update(); }

private:
	void Update()
	{
		AndroidGlue::PumpEvents( false );

		/* Songs can load hundreds per second from the cache; a JNI call and
		 * a redraw for each would only slow that down. */
		if( !m_LastSent.IsZero() && m_LastSent.Ago() < 0.1f )
			return;
		m_LastSent.Touch();
		AndroidGlue::SetLoadingStatus( m_sText, m_progress, m_indeterminate ? 0 : m_totalWork );
	}

	RString m_sText;
	RageTimer m_LastSent = RageTimer( 0, 0 );
};
#define USE_LOADING_WINDOW_ANDROID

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
