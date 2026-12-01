#include "global.h"
#include "RageSoundDriver_AAudio.h"
#include "RageLog.h"
#include "RageUtil.h"
#include "PrefsManager.h"
#include "archutils/Android/AndroidGlue.h"

#include <ctime>

REGISTER_SOUND_DRIVER_CLASS( AAudio );

static RageSoundDriver_AAudio *g_pDriver = nullptr;

RageSoundDriver_AAudio::RageSoundDriver_AAudio():
	m_pStream(nullptr), m_iSampleRate(48000), m_iFramesWritten(0), m_bRestartPending(false)
{
}

RageSoundDriver_AAudio::~RageSoundDriver_AAudio()
{
	AndroidGlue::SetPauseCallback( nullptr );
	g_pDriver = nullptr;
	CloseStream();
}

RString RageSoundDriver_AAudio::OpenStream()
{
	AAudioStreamBuilder *pBuilder = nullptr;
	aaudio_result_t r = AAudio_createStreamBuilder( &pBuilder );
	if( r != AAUDIO_OK )
		return ssprintf( "AAudio_createStreamBuilder: %s", AAudio_convertResultToText(r) );

	AAudioStreamBuilder_setDirection( pBuilder, AAUDIO_DIRECTION_OUTPUT );
	AAudioStreamBuilder_setSharingMode( pBuilder, AAUDIO_SHARING_MODE_SHARED );
	AAudioStreamBuilder_setPerformanceMode( pBuilder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY );
	AAudioStreamBuilder_setFormat( pBuilder, AAUDIO_FORMAT_PCM_I16 );
	AAudioStreamBuilder_setChannelCount( pBuilder, 2 );
	// Leave the rate unspecified so we get the device's native rate and
	// avoid a resampler in the audio path; RageSound resamples instead.
	if( PREFSMAN->m_iSoundPreferredSampleRate > 0 )
		AAudioStreamBuilder_setSampleRate( pBuilder, PREFSMAN->m_iSoundPreferredSampleRate );
	AAudioStreamBuilder_setDataCallback( pBuilder, DataCallback, this );
	AAudioStreamBuilder_setErrorCallback( pBuilder, ErrorCallback, this );

	r = AAudioStreamBuilder_openStream( pBuilder, &m_pStream );
	AAudioStreamBuilder_delete( pBuilder );
	if( r != AAUDIO_OK )
	{
		m_pStream = nullptr;
		return ssprintf( "AAudioStreamBuilder_openStream: %s", AAudio_convertResultToText(r) );
	}

	m_iSampleRate = AAudioStream_getSampleRate( m_pStream );

	// Double-buffer at the burst size: the lowest latency that's normally glitch-free.
	const int32_t iBurst = AAudioStream_getFramesPerBurst( m_pStream );
	AAudioStream_setBufferSizeInFrames( m_pStream, iBurst * 2 );

	return RString();
}

void RageSoundDriver_AAudio::CloseStream()
{
	if( m_pStream == nullptr )
		return;
	AAudioStream_requestStop( m_pStream );
	AAudioStream_close( m_pStream );
	m_pStream = nullptr;
}

RString RageSoundDriver_AAudio::Init()
{
	RString sError = OpenStream();
	if( !sError.empty() )
		return sError;

	LOG->Info( "AAudio: %d Hz, burst %d frames, buffer %d frames, %s",
		m_iSampleRate, AAudioStream_getFramesPerBurst(m_pStream),
		AAudioStream_getBufferSizeInFrames(m_pStream),
		AAudioStream_getPerformanceMode(m_pStream) == AAUDIO_PERFORMANCE_MODE_LOW_LATENCY ? "low latency" : "normal latency" );

	StartDecodeThread();

	aaudio_result_t r = AAudioStream_requestStart( m_pStream );
	if( r != AAUDIO_OK )
		return ssprintf( "AAudioStream_requestStart: %s", AAudio_convertResultToText(r) );

	g_pDriver = this;
	AndroidGlue::SetPauseCallback( OnPause );
	return RString();
}

aaudio_data_callback_result_t RageSoundDriver_AAudio::DataCallback( AAudioStream *, void *pUser, void *pAudioData, int32_t iNumFrames )
{
	RageSoundDriver_AAudio *pThis = static_cast<RageSoundDriver_AAudio*>( pUser );
	const std::int64_t iFrame = pThis->m_iFramesWritten.load();
	pThis->Mix( static_cast<std::int16_t*>(pAudioData), iNumFrames, iFrame, pThis->GetPosition() );
	pThis->m_iFramesWritten.store( iFrame + iNumFrames );
	return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void RageSoundDriver_AAudio::ErrorCallback( AAudioStream *, void *pUser, aaudio_result_t iError )
{
	// Typically AAUDIO_ERROR_DISCONNECTED when headphones or Bluetooth come
	// and go.  The stream can't be reopened from this callback's thread.
	RageSoundDriver_AAudio *pThis = static_cast<RageSoundDriver_AAudio*>( pUser );
	pThis->m_bRestartPending = true;
}

void RageSoundDriver_AAudio::OnPause( bool bPaused )
{
	if( g_pDriver == nullptr || g_pDriver->m_pStream == nullptr )
		return;
	if( bPaused )
		AAudioStream_requestPause( g_pDriver->m_pStream );
	else
		AAudioStream_requestStart( g_pDriver->m_pStream );
}

void RageSoundDriver_AAudio::Update()
{
	if( m_bRestartPending.exchange(false) )
	{
		/* The output device changed.  AAudio streams can't be rerouted, so
		 * open a new one; m_iFramesWritten carries on, keeping the timeline
		 * continuous for RageSound. */
		LOG->Info( "AAudio: output device changed; reopening stream" );
		AAudioStream *pOld = m_pStream;
		m_pStream = nullptr;
		if( pOld != nullptr )
		{
			AAudioStream_requestStop( pOld );
			AAudioStream_close( pOld );
		}
		RString sError = OpenStream();
		if( sError.empty() )
			AAudioStream_requestStart( m_pStream );
		else
			LOG->Warn( "AAudio: %s", sError.c_str() );
	}

	RageSoundDriver::Update();
}

/* The frame currently being heard, in the same timeline as the frame numbers
 * we pass to Mix().  AAudio timestamps tell us when a given frame reached the
 * speaker; extrapolate from there. */
std::int64_t RageSoundDriver_AAudio::GetPosition() const
{
	const std::int64_t iWritten = m_iFramesWritten.load();
	if( m_pStream == nullptr )
		return iWritten;

	std::int64_t iPresentedFrame = 0, iPresentedTime = 0;
	if( AAudioStream_getTimestamp(m_pStream, CLOCK_MONOTONIC, &iPresentedFrame, &iPresentedTime) == AAUDIO_OK )
	{
		/* AAudio counts frames from the start of this stream, which matches
		 * m_iFramesWritten except after a reopen; correct by the difference
		 * between the two write counters. */
		const std::int64_t iOffset = iWritten - AAudioStream_getFramesWritten( m_pStream );
		timespec ts;
		clock_gettime( CLOCK_MONOTONIC, &ts );
		const std::int64_t iNow = std::int64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
		std::int64_t iPos = iPresentedFrame + iOffset + (iNow - iPresentedTime) * m_iSampleRate / 1000000000;
		return std::min( iPos, iWritten );
	}

	// No timestamp yet (stream just started): assume a full buffer is queued.
	return std::max<std::int64_t>( 0, iWritten - AAudioStream_getBufferSizeInFrames(m_pStream) );
}

float RageSoundDriver_AAudio::GetPlayLatency() const
{
	if( m_pStream == nullptr )
		return 0;
	return float( AAudioStream_getBufferSizeInFrames(m_pStream) ) / m_iSampleRate;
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
