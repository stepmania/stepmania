#ifndef RAGE_SOUND_DRIVER_AAUDIO_H
#define RAGE_SOUND_DRIVER_AAUDIO_H

#include "RageSoundDriver.h"

#include <aaudio/AAudio.h>
#include <atomic>
#include <cstdint>

/* Low-latency output through AAudio (Android 8.0+).  AAudio pulls audio on its
 * own high-priority thread; we fill it from the generic software mixer. */
class RageSoundDriver_AAudio: public RageSoundDriver
{
public:
	RageSoundDriver_AAudio();
	~RageSoundDriver_AAudio();

	RString Init();
	std::int64_t GetPosition() const;
	float GetPlayLatency() const;
	int GetSampleRate() const { return m_iSampleRate; }
	void Update();

private:
	static aaudio_data_callback_result_t DataCallback( AAudioStream *pStream, void *pUser, void *pAudioData, int32_t iNumFrames );
	static void ErrorCallback( AAudioStream *pStream, void *pUser, aaudio_result_t iError );
	static void OnPause( bool bPaused );

	RString OpenStream();
	void CloseStream();

	AAudioStream *m_pStream;
	int m_iSampleRate;
	std::atomic<std::int64_t> m_iFramesWritten;
	std::atomic<bool> m_bRestartPending;
};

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
