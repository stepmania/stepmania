/* MovieTexture_FFMpeg - FFMpeg movie renderer. */

#ifndef RAGE_MOVIE_TEXTURE_FFMPEG_H
#define RAGE_MOVIE_TEXTURE_FFMPEG_H

#include "MovieTexture_Generic.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

struct RageSurface;

namespace avcodec
{
	extern "C"
	{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#include <libavutil/pixdesc.h>
	}
};

#define STEPMANIA_FFMPEG_BUFFER_SIZE 4096
// Scaling happens on the decoding thread, but it still competes with the game
// for CPU; bilinear is plenty for downscaling a movie.
static const int kSwsFlags = SWS_BILINEAR;

class MovieTexture_FFMpeg : public MovieTexture_Generic
{
public:
	MovieTexture_FFMpeg(RageTextureID ID);

	static RageSurface* AVCodecCreateCompatibleSurface(int iTextureWidth, int iTextureHeight, bool bPreferHighColor, int& iAVTexfmt, MovieDecoderPixelFormatYCbCr& fmtout);
};

class RageMovieTextureDriver_FFMpeg : public RageMovieTextureDriver
{
public:
	virtual RageMovieTexture* Create(RageTextureID ID, RString& sError);
	static RageSurface* AVCodecCreateCompatibleSurface(int iTextureWidth, int iTextureHeight, bool bPreferHighColor, int& iAVTexfmt, MovieDecoderPixelFormatYCbCr& fmtout);
};

class MovieDecoder_FFMpeg : public MovieDecoder
{
public:
	MovieDecoder_FFMpeg();
	~MovieDecoder_FFMpeg();

	RString Open(RString sFile);
	void Close();

	RageSurface* CreateCompatibleSurface(bool bPreferHighColor, MovieDecoderPixelFormatYCbCr& fmtout);
	int GetWidth() const { return out_width_; }
	int GetHeight() const { return out_height_; }
	int GetSourceWidth() const { return source_width_; }
	int GetSourceHeight() const { return source_height_; }
	void GetYUVColorInfo(bool& bBT709, bool& bFullRange) const;

	bool Start();
	MovieFrame* PeekFrame(int iIndex);
	void PopFrame();
	void SetLooping(bool bLoop);
	void Rewind();

private:
	RString OpenCodec();
	bool OpenCodecContext(const avcodec::AVCodec* pCodec);
	void FreeCodecContext();

	// Everything below runs on the decoding thread.
	void DecodingThread();

	// Decode the next frame into av_frame_.
	// Returns 1 on success, 0 on EOF, -1 on fatal error.
	int DecodeNextFrame();

	// Convert av_frame_ into a buffer laid out like the output surface.
	bool ConvertFrame(std::uint8_t* pDest);
	bool ScaleFrame(avcodec::AVPixelFormat dstFormat, std::uint8_t* const dst[4], const int dstStride[4]);

	bool SeekToStart();

	avcodec::AVFormatContext* av_format_context_ = nullptr;
	avcodec::AVStream* av_stream_ = nullptr;
	avcodec::AVCodecContext* av_stream_codec_ = nullptr;
	avcodec::AVPacket* av_packet_ = nullptr;
	avcodec::AVFrame* av_frame_ = nullptr;
	avcodec::SwsContext* av_sws_context_ = nullptr;
	int sws_src_width_ = 0, sws_src_height_ = 0, sws_src_format_ = -1;
	avcodec::AVPixelFormat sws_dst_format_ = avcodec::AV_PIX_FMT_NONE;
	// NV12 staging frame for sources that can't be copied directly.
	avcodec::AVFrame* av_nv12_frame_ = nullptr;
	unsigned char* av_buffer_ = nullptr;
	avcodec::AVIOContext* av_io_context_ = nullptr;

	// Output format, chosen by CreateCompatibleSurface.
	MovieDecoderPixelFormatYCbCr out_yuv_ = PixelFormatYCbCr_Invalid;
	avcodec::AVPixelFormat av_pixel_format_ = avcodec::AV_PIX_FMT_NONE;
	int source_width_ = 0;
	int source_height_ = 0;
	int out_width_ = 0;
	int out_height_ = 0;
	int out_pitch_ = 0;
	int out_rows_ = 0;
	bool bt709_ = false;
	bool full_range_ = false;

	// Decoder state.
	bool packet_pending_ = false;
	bool input_eof_ = false;
	std::int64_t base_pts_;
	float last_timestamp_ = 0;
	float frame_duration_ = 1.0f / 30;
	int frames_this_pass_ = 0;

	// The frame queue.  Slots cycle between free_ and ready_; the main thread
	// only touches ready_ slots, the decoding thread only free ones.
	static const int kNumSlots = 4;
	std::vector<std::uint8_t> slot_pixels_[kNumSlots];
	MovieFrame slot_frames_[kNumSlots];
	std::deque<int> ready_;
	std::vector<int> free_;

	std::thread thread_;
	std::mutex mutex_;
	std::condition_variable cond_;
	// Protected by mutex_:
	bool quit_ = false;
	bool loop_ = true;
	bool rewind_requested_ = false;
	bool finished_ = false;		// reached the end and isn't looping
	bool failed_ = false;
	bool first_frame_done_ = false;
	int generation_ = 0;		// bumped by Rewind() to discard stale frames
};

static struct AVPixelFormat_t
{
	int bpp;
	std::uint32_t masks[4];
	avcodec::AVPixelFormat pf;
	bool bHighColor;
	bool bByteSwapOnLittleEndian;
	MovieDecoderPixelFormatYCbCr YUV;
} AVPixelFormats[] = {
	{
		32,
		{ 0xFF000000,
		  0x00FF0000,
		  0x0000FF00,
		  0x000000FF },
		avcodec::AV_PIX_FMT_YUYV422,
		false, /* N/A */
		true,
		PixelFormatYCbCr_YUYV422,
	},
	{
		32,
		{ 0x0000FF00,
		  0x00FF0000,
		  0xFF000000,
		  0x000000FF },
		avcodec::AV_PIX_FMT_BGRA,
		true,
		true,
		PixelFormatYCbCr_Invalid,
	},
	{
		32,
		{ 0x00FF0000,
		  0x0000FF00,
		  0x000000FF,
		  0xFF000000 },
		avcodec::AV_PIX_FMT_ARGB,
		true,
		true,
		PixelFormatYCbCr_Invalid,
	},
	{
		24,
		{ 0xFF0000,
		  0x00FF00,
		  0x0000FF,
		  0x000000 },
		avcodec::AV_PIX_FMT_RGB24,
		true,
		true,
		PixelFormatYCbCr_Invalid,
	},
	{
		24,
		{ 0x0000FF,
		  0x00FF00,
		  0xFF0000,
		  0x000000 },
		avcodec::AV_PIX_FMT_BGR24,
		true,
		true,
		PixelFormatYCbCr_Invalid,
	},
	{
		16,
		{ 0x7C00,
		  0x03E0,
		  0x001F,
		  0x0000 },
		avcodec::AV_PIX_FMT_RGB555,
		false,
		false,
		PixelFormatYCbCr_Invalid,
	},
	{ 0, { 0,0,0,0 }, avcodec::AV_PIX_FMT_NB, true, false, PixelFormatYCbCr_Invalid }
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
