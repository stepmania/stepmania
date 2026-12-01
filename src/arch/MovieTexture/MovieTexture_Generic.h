#ifndef RAGE_MOVIE_TEXTURE_GENERIC_H
#define RAGE_MOVIE_TEXTURE_GENERIC_H

#include "MovieTexture.h"

#include <cstdint>

class FFMpeg_Helper;
struct RageSurface;
struct RageTextureLock;
class RageTextureRenderTarget;
class Sprite;

enum MovieDecoderPixelFormatYCbCr
{
	PixelFormatYCbCr_YUYV422,
	/* 4:2:0 planes packed into an RGBA8 surface, four samples per pixel:
	 * every pair of luma rows is followed by one row of interleaved Cb/Cr
	 * samples, so the surface is width/4 x height*3/2.  Converted to RGB by
	 * EffectMode_YUV420. */
	PixelFormatYCbCr_YUV420,
	NUM_PixelFormatYCbCr,
	PixelFormatYCbCr_Invalid
};

/* A decoded frame, ready to upload: pPixels is laid out like the surface
 * returned by MovieDecoder::CreateCompatibleSurface. */
struct MovieFrame
{
	float fTimestamp = 0;	// seconds; the first frame is always 0
	float fDuration = 0;	// seconds
	bool bLoopStart = false;	// the first frame after the movie looped
	std::uint8_t *pPixels = nullptr;
};

/* Decodes and converts frames on its own thread, into a small queue that
 * the texture consumes from the main thread. */
class MovieDecoder
{
public:
	virtual ~MovieDecoder() { }

	virtual RString Open( RString sFile ) = 0;
	/* Stops decoding.  Called before the decoder is deleted. */
	virtual void Close() = 0;

	/*
	 * Choose the output format and create a surface describing it.  This
	 * should be a surface which is realtime-compatible with DISPLAY, and
	 * should attempt to obey bPreferHighColor.
	 *
	 * If DISPLAY supports the EffectMode_YUV420 or EffectMode_YUYV422 effect,
	 * this may be a packed YUV surface; if used, set fmtout.
	 */
	virtual RageSurface *CreateCompatibleSurface( bool bPreferHighColor, MovieDecoderPixelFormatYCbCr &fmtout ) = 0;

	/* The dimensions of the output image, in pixels (before aspect ratio
	 * adjustments).  Final once CreateCompatibleSurface has been called. */
	virtual int GetWidth() const = 0;
	virtual int GetHeight() const = 0;

	/* The movie's own size.  Movies may be decoded smaller than this, but
	 * the texture still reports this size, so actors don't change size. */
	virtual int GetSourceWidth() const { return GetWidth(); }
	virtual int GetSourceHeight() const { return GetHeight(); }

	/* Return the aspect ratio of a pixel in the image.  Usually 1. */
	virtual float GetSourceAspectRatio() const { return 1.0f; }

	/* For PixelFormatYCbCr_YUV420: the color matrix and range of the samples. */
	virtual void GetYUVColorInfo( bool &bBT709, bool &bFullRange ) const { bBT709 = false; bFullRange = false; }

	/* Start decoding in the background.  Waits for the first frame; returns
	 * false if the movie couldn't be decoded at all. */
	virtual bool Start() = 0;

	/* Frames ready for display, in order.  iIndex 0 is the oldest. Returns
	 * nullptr if fewer than iIndex+1 frames are ready.  The frame stays valid
	 * until it's popped. */
	virtual MovieFrame *PeekFrame( int iIndex = 0 ) = 0;
	virtual void PopFrame() = 0;

	virtual void SetLooping( bool bLoop ) = 0;

	/* Restart from the first frame.  Frames already queued are discarded. */
	virtual void Rewind() = 0;
};


class MovieTexture_Generic: public RageMovieTexture
{
public:
	MovieTexture_Generic( RageTextureID ID, MovieDecoder *pDecoder );
	virtual ~MovieTexture_Generic();
	RString Init();

	/* only called by RageTextureManager::InvalidateTextures */
	void Invalidate();

	virtual void Reload();

	virtual void SetPosition( float fSeconds );

	// UpdateMovie tells the MovieTexture to update the displayed frame based
	// on fSeconds passed in. (e.g., 5.9 input means show the frame that should
	// be displayed 5.9 seconds into the movie).
	virtual void UpdateMovie( float fSeconds );
	virtual void SetPlaybackRate( float fRate ) { m_fRate = fRate; }
	void SetLooping( bool bLooping=true );
	std::uintptr_t GetTexHandle() const;

	static EffectMode GetEffectMode( MovieDecoderPixelFormatYCbCr fmt );

private:
	MovieDecoder *m_pDecoder;

	float m_fRate;
	bool m_bLoop;

	// If true, halts all decoding and display.
	bool m_failure = false;

	std::uintptr_t m_uTexHandle;
	RageTextureRenderTarget *m_pRenderTarget;
	RageTexture *m_pTextureIntermediate;
	Sprite *m_pSprite;

	RageSurface *m_pSurface;

	RageTextureLock *m_pTextureLock;

	/* The time the movie is actually at: */
	float m_fClock;
	/* When the frame on screen stops being current. */
	float m_fShownFrameEnd = 0;
	bool m_bShownFrame = false;

	void UploadFrame( const MovieFrame &frame );

	void CreateTexture();
	void DestroyTexture();
};

#endif

/*
 * (c) 2003-2005 Glenn Maynard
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
