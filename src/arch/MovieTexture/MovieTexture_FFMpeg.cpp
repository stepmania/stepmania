#include "global.h"
#include "MovieTexture_FFMpeg.h"

#include "Preference.h"
#include "RageDisplay.h"
#include "RageLog.h"
#include "RageUtil.h"
#include "RageFile.h"
#include "RageSurface.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>

#if defined(ANDROID)
#include "archutils/Android/AndroidGlue.h"
namespace avcodec
{
	extern "C"
	{
#include <libavcodec/jni.h>
	}
}
#endif

/* Movies are scaled down while decoding to what's needed to cover a screen
 * this tall (with the display's aspect ratio); 0 means the display itself.
 * Decoding at a higher resolution than the screen only costs time and
 * texture memory. */
static Preference<int> g_iMovieMaxHeight( "MovieMaxHeight", 0 );

#if defined(ANDROID)
/* Decode HD movies with the device's hardware decoder (MediaCodec). */
static Preference<bool> g_bMovieHardwareDecoding( "MovieHardwareDecoding", true );
#endif

static void FixLilEndian()
{
	if constexpr (!Endian::little) {
		return;
	}

	static bool Initialized = false;
	if (Initialized)
		return;
	Initialized = true;

	for (int i = 0; i < AVPixelFormats[i].bpp; ++i)
	{
		AVPixelFormat_t& pf = AVPixelFormats[i];

		if (!pf.bByteSwapOnLittleEndian)
			continue;

		for (int mask = 0; mask < 4; ++mask)
		{
			int m = pf.masks[mask];
			switch (pf.bpp)
			{
			case 24: m = Swap24(m); break;
			case 32: m = Swap32(m); break;
			default:
				FAIL_M(ssprintf("Unsupported BPP value: %i", pf.bpp));
			}
			pf.masks[mask] = m;
		}
	}
}

static int FindCompatibleAVFormat(bool bHighColor)
{
	for (int i = 0; AVPixelFormats[i].bpp; ++i)
	{
		AVPixelFormat_t& fmt = AVPixelFormats[i];
		if (fmt.YUV != PixelFormatYCbCr_Invalid)
		{
			EffectMode em = MovieTexture_Generic::GetEffectMode(fmt.YUV);
			if (!DISPLAY->IsEffectModeSupported(em))
				continue;
		}
		else if (fmt.bHighColor != bHighColor)
		{
			continue;
		}

		RagePixelFormat pixfmt = DISPLAY->FindPixelFormat(fmt.bpp,
			fmt.masks[0],
			fmt.masks[1],
			fmt.masks[2],
			fmt.masks[3],
			true /* realtime */
		);

		if (pixfmt == RagePixelFormat_Invalid)
			continue;

		return i;
	}

	return -1;
}

RageSurface* RageMovieTextureDriver_FFMpeg::AVCodecCreateCompatibleSurface(int iTextureWidth, int iTextureHeight, bool bPreferHighColor, int& iAVTexfmt, MovieDecoderPixelFormatYCbCr& fmtout)
{
	FixLilEndian();

	int iAVTexfmtIndex = FindCompatibleAVFormat(bPreferHighColor);
	if (iAVTexfmtIndex == -1)
		iAVTexfmtIndex = FindCompatibleAVFormat(!bPreferHighColor);

	if (iAVTexfmtIndex == -1)
	{
		/* No dice.  Use the first avcodec format of the preferred bit depth,
		 * and let the display system convert. */
		for (iAVTexfmtIndex = 0; AVPixelFormats[iAVTexfmtIndex].bpp; ++iAVTexfmtIndex)
			if (AVPixelFormats[iAVTexfmtIndex].bHighColor == bPreferHighColor)
				break;
		ASSERT(AVPixelFormats[iAVTexfmtIndex].bpp != 0);
	}

	const AVPixelFormat_t* pfd = &AVPixelFormats[iAVTexfmtIndex];
	iAVTexfmt = pfd->pf;
	fmtout = pfd->YUV;

	LOG->Trace("Texture pixel format: %i %i (%ibpp, %08x %08x %08x %08x)", iAVTexfmt, fmtout,
		pfd->bpp, pfd->masks[0], pfd->masks[1], pfd->masks[2], pfd->masks[3]);

	if (pfd->YUV == PixelFormatYCbCr_YUYV422)
		iTextureWidth /= 2;

	return CreateSurface(iTextureWidth, iTextureHeight, pfd->bpp,
		pfd->masks[0], pfd->masks[1], pfd->masks[2], pfd->masks[3]);
}

MovieDecoder_FFMpeg::MovieDecoder_FFMpeg()
{
	FixLilEndian();
	base_pts_ = AV_NOPTS_VALUE;
}

MovieDecoder_FFMpeg::~MovieDecoder_FFMpeg()
{
	Close();

	if (av_io_context_ != nullptr)
	{
		RageFile* file = (RageFile*)av_io_context_->opaque;
		file->Close();
		delete file;
		// avio may have replaced the buffer we gave it.
		avcodec::av_freep(&av_io_context_->buffer);
		avcodec::avio_context_free(&av_io_context_);
	}
	else if (av_buffer_ != nullptr)
	{
		avcodec::av_free(av_buffer_);
	}
}

void MovieDecoder_FFMpeg::GetYUVColorInfo(bool& bBT709, bool& bFullRange) const
{
	bBT709 = bt709_;
	bFullRange = full_range_;
}

/* A 32-bit mask selecting byte iByte of a pixel in memory, whatever the
 * endianness. */
static std::uint32_t MaskForByte(int iByte)
{
	std::uint8_t bytes[4] = { 0, 0, 0, 0 };
	bytes[iByte] = 0xFF;
	std::uint32_t mask;
	memcpy(&mask, bytes, sizeof(mask));
	return mask;
}

RageSurface* MovieDecoder_FFMpeg::CreateCompatibleSurface(bool bPreferHighColor, MovieDecoderPixelFormatYCbCr& fmtout)
{
	RageSurface* pSurface = nullptr;

	/* Preferred: the 4:2:0 planes packed into an RGBA texture, converted by
	 * a shader.  1.5 bytes per pixel, and no color conversion on the CPU. */
	if (DISPLAY->IsEffectModeSupported(EffectMode_YUV420))
	{
		// The layout needs the width to be a multiple of 4 and the height even.
		const int iWidth = std::max(4, (out_width_ + 2) / 4 * 4);
		const int iHeight = std::max(2, (out_height_ + 1) / 2 * 2);
		const std::uint32_t masks[4] = { MaskForByte(0), MaskForByte(1), MaskForByte(2), MaskForByte(3) };
		const int iMaxTextureSize = DISPLAY->GetMaxTextureSize();
		const bool bFits = power_of_two(iWidth / 4) <= iMaxTextureSize &&
			power_of_two(iHeight * 3 / 2) <= iMaxTextureSize;
		if (bFits && DISPLAY->FindPixelFormat(32, masks[0], masks[1], masks[2], masks[3], true) != RagePixelFormat_Invalid)
		{
			out_width_ = iWidth;
			out_height_ = iHeight;
			out_yuv_ = PixelFormatYCbCr_YUV420;
			av_pixel_format_ = avcodec::AV_PIX_FMT_NV12;
			pSurface = CreateSurface(iWidth / 4, iHeight * 3 / 2, 32, masks[0], masks[1], masks[2], masks[3]);
			fmtout = out_yuv_;
			LOG->Trace("Texture pixel format: packed YUV 4:2:0 (%s, %s range)",
				bt709_ ? "BT.709" : "BT.601", full_range_ ? "full" : "limited");
		}
	}

	if (pSurface == nullptr)
	{
		// YUYV422 packs two pixels per texel.
		out_width_ = std::max(2, (out_width_ + 1) / 2 * 2);
		pSurface = RageMovieTextureDriver_FFMpeg::AVCodecCreateCompatibleSurface(out_width_, out_height_, bPreferHighColor, *ConvertValue<int>(&av_pixel_format_), fmtout);
		out_yuv_ = fmtout;
	}

	out_pitch_ = pSurface->pitch;
	out_rows_ = pSurface->h;
	return pSurface;
}

bool MovieDecoder_FFMpeg::Start()
{
	ASSERT(out_pitch_ != 0); // CreateCompatibleSurface first

	for (int i = 0; i < kNumSlots; ++i)
	{
		slot_pixels_[i].resize(static_cast<std::size_t>(out_pitch_) * out_rows_);
		slot_frames_[i].pPixels = slot_pixels_[i].data();
		free_.push_back(i);
	}
	av_packet_ = avcodec::av_packet_alloc();
	av_frame_ = avcodec::av_frame_alloc();

	thread_ = std::thread(&MovieDecoder_FFMpeg::DecodingThread, this);

	// Wait for the first frame, so the texture has something in it.  Don't
	// hang the game if the decoder is stuck, though.
	using std::chrono::operator""s;
	std::unique_lock<std::mutex> lock(mutex_);
	cond_.wait_for(lock, 10s, [this] { return first_frame_done_ || finished_; });
	if (!first_frame_done_ && !finished_)
		LOG->Warn("Timed out waiting for the first movie frame");
	return first_frame_done_ || !finished_;
}

MovieFrame* MovieDecoder_FFMpeg::PeekFrame(int iIndex)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (iIndex >= static_cast<int>(ready_.size()))
		return nullptr;
	return &slot_frames_[ready_[iIndex]];
}

void MovieDecoder_FFMpeg::PopFrame()
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (ready_.empty())
			return;
		free_.push_back(ready_.front());
		ready_.pop_front();
	}
	cond_.notify_all();
}

void MovieDecoder_FFMpeg::SetLooping(bool bLoop)
{
	std::lock_guard<std::mutex> lock(mutex_);
	loop_ = bLoop;
}

void MovieDecoder_FFMpeg::Rewind()
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for (int iSlot : ready_)
			free_.push_back(iSlot);
		ready_.clear();
		rewind_requested_ = true;
		++generation_;
	}
	cond_.notify_all();
}

void MovieDecoder_FFMpeg::DecodingThread()
{
	bool bLoopStart = false;
	for (;;)
	{
		int iSlot, iGeneration;
		{
			std::unique_lock<std::mutex> lock(mutex_);
			cond_.wait(lock, [this] {
				return quit_ || rewind_requested_ || (!finished_ && !free_.empty());
			});
			if (quit_)
				return;
			if (rewind_requested_)
			{
				rewind_requested_ = false;
				finished_ = false;
				lock.unlock();
				bLoopStart = false;
				if (!SeekToStart())
				{
					lock.lock();
					finished_ = true;
					cond_.notify_all();
				}
				continue;
			}
			iSlot = free_.back();
			free_.pop_back();
			iGeneration = generation_;
		}

		int iRet = DecodeNextFrame();
		if (iRet == 1 && !ConvertFrame(slot_pixels_[iSlot].data()))
			iRet = -1;

		std::unique_lock<std::mutex> lock(mutex_);
		if (iRet != 1)
			free_.push_back(iSlot);
		if (iGeneration != generation_)
		{
			// Rewound while we were decoding; this frame is stale.
			if (iRet == 1)
				free_.push_back(iSlot);
			continue;
		}

		if (iRet < 0)
		{
			failed_ = finished_ = true;
			cond_.notify_all();
			continue;
		}

		if (iRet == 0)
		{
			// End of the movie.  A single-frame movie just stays up.
			if (!loop_ || frames_this_pass_ <= 1)
			{
				finished_ = true;
				cond_.notify_all();
				continue;
			}
			lock.unlock();
			if (SeekToStart())
			{
				bLoopStart = true;
			}
			else
			{
				lock.lock();
				finished_ = true;
				cond_.notify_all();
			}
			continue;
		}

		MovieFrame& frame = slot_frames_[iSlot];
		frame.fTimestamp = last_timestamp_;
		frame.fDuration = frame_duration_;
		frame.bLoopStart = bLoopStart;
		bLoopStart = false;
		ready_.push_back(iSlot);
		first_frame_done_ = true;
		cond_.notify_all();
	}
}

int MovieDecoder_FFMpeg::DecodeNextFrame()
{
	int iErrors = 0;
	for (;;)
	{
		int ret = avcodec::avcodec_receive_frame(av_stream_codec_, av_frame_);
		if (ret == 0)
		{
			// The first frame of each pass is shown at 0.
			float fTime = last_timestamp_ + frame_duration_;
			const std::int64_t pts = av_frame_->best_effort_timestamp;
			if (pts != AV_NOPTS_VALUE)
			{
				if (base_pts_ == AV_NOPTS_VALUE)
					base_pts_ = pts;
				fTime = static_cast<float>((pts - base_pts_) * av_q2d(av_stream_->time_base));
			}
			if (frames_this_pass_ == 0)
				fTime = 0;
			last_timestamp_ = std::max(fTime, 0.0f);
			++frames_this_pass_;
			return 1;
		}
		if (ret == AVERROR_EOF)
			return 0;
		if (ret != AVERROR(EAGAIN))
		{
			// A bad frame; keep going unless the stream is hopeless.
			if (++iErrors > 100)
			{
				LOG->Warn("Too many movie decoding errors; giving up");
				return -1;
			}
			continue;
		}
		if (input_eof_)
			return 0;

		// The decoder wants more input.
		if (!packet_pending_)
		{
			ret = avcodec::av_read_frame(av_format_context_, av_packet_);
			if (ret < 0)
			{
				// End of file: flush the frames the decoder is holding.
				avcodec::avcodec_send_packet(av_stream_codec_, nullptr);
				input_eof_ = true;
				continue;
			}
			if (av_packet_->stream_index != av_stream_->index)
			{
				// It's not for the video stream; ignore it.
				avcodec::av_packet_unref(av_packet_);
				continue;
			}
			packet_pending_ = true;
		}

		ret = avcodec::avcodec_send_packet(av_stream_codec_, av_packet_);
		if (ret == AVERROR(EAGAIN))
			continue; // drain a frame first; the packet stays pending
		packet_pending_ = false;
		avcodec::av_packet_unref(av_packet_);
		if (ret < 0 && ++iErrors > 100)
		{
			LOG->Warn("Too many movie decoding errors; giving up");
			return -1;
		}
	}
}

bool MovieDecoder_FFMpeg::ScaleFrame(avcodec::AVPixelFormat dstFormat, std::uint8_t* const dst[4], const int dstStride[4])
{
	const avcodec::AVFrame* pFrame = av_frame_;
	const bool bReinit = av_sws_context_ == nullptr || sws_src_width_ != pFrame->width ||
		sws_src_height_ != pFrame->height || sws_src_format_ != pFrame->format || sws_dst_format_ != dstFormat;
	if (bReinit)
	{
		avcodec::sws_freeContext(av_sws_context_);
		av_sws_context_ = avcodec::sws_getContext(
			pFrame->width, pFrame->height, static_cast<avcodec::AVPixelFormat>(pFrame->format),
			out_width_, out_height_, dstFormat,
			kSwsFlags, nullptr, nullptr, nullptr);
		if (av_sws_context_ == nullptr)
		{
			LOG->Warn("Cannot initialize sws conversion context for (%d,%d) %d->%d",
				pFrame->width, pFrame->height, pFrame->format, dstFormat);
			return false;
		}
		sws_src_width_ = pFrame->width;
		sws_src_height_ = pFrame->height;
		sws_src_format_ = pFrame->format;
		sws_dst_format_ = dstFormat;

		// Use the movie's own color matrix and range.  YUV outputs keep the
		// source's range, except YUYV422, whose shader expects limited range.
		const int* pCoefficients = avcodec::sws_getCoefficients(bt709_ ? SWS_CS_ITU709 : SWS_CS_ITU601);
		int iDstRange = 1;
		if (dstFormat == avcodec::AV_PIX_FMT_NV12)
			iDstRange = full_range_;
		else if (dstFormat == avcodec::AV_PIX_FMT_YUYV422)
			iDstRange = 0;
		avcodec::sws_setColorspaceDetails(av_sws_context_, pCoefficients, full_range_,
			pCoefficients, iDstRange, 0, 1 << 16, 1 << 16);
	}

	avcodec::sws_scale(av_sws_context_, pFrame->data, pFrame->linesize, 0, pFrame->height, dst, dstStride);
	return true;
}

bool MovieDecoder_FFMpeg::ConvertFrame(std::uint8_t* pDest)
{
	if (out_yuv_ != PixelFormatYCbCr_YUV420)
	{
		std::uint8_t* dst[4] = { pDest, nullptr, nullptr, nullptr };
		int dstStride[4] = { out_pitch_, 0, 0, 0 };
		return ScaleFrame(av_pixel_format_, dst, dstStride);
	}

	/* Most movies are 4:2:0 already (MediaCodec gives NV12): copy the planes
	 * straight into place.  Anything else goes through sws into NV12 first. */
	const avcodec::AVFrame* pFrame = av_frame_;
	const bool bSameSize = pFrame->width == out_width_ && pFrame->height == out_height_;
	const std::uint8_t *pY, *pU = nullptr, *pV = nullptr, *pUV = nullptr;
	int iYStride, iUStride = 0, iVStride = 0, iUVStride = 0;
	switch (bSameSize ? pFrame->format : avcodec::AV_PIX_FMT_NONE)
	{
	case avcodec::AV_PIX_FMT_YUV420P:
	case avcodec::AV_PIX_FMT_YUVJ420P:
		pY = pFrame->data[0]; iYStride = pFrame->linesize[0];
		pU = pFrame->data[1]; iUStride = pFrame->linesize[1];
		pV = pFrame->data[2]; iVStride = pFrame->linesize[2];
		break;
	case avcodec::AV_PIX_FMT_NV12:
		pY = pFrame->data[0]; iYStride = pFrame->linesize[0];
		pUV = pFrame->data[1]; iUVStride = pFrame->linesize[1];
		break;
	default:
		if (av_nv12_frame_ == nullptr)
		{
			av_nv12_frame_ = avcodec::av_frame_alloc();
			av_nv12_frame_->format = avcodec::AV_PIX_FMT_NV12;
			av_nv12_frame_->width = out_width_;
			av_nv12_frame_->height = out_height_;
			if (avcodec::av_frame_get_buffer(av_nv12_frame_, 0) < 0)
			{
				avcodec::av_frame_free(&av_nv12_frame_);
				return false;
			}
		}
		if (!ScaleFrame(avcodec::AV_PIX_FMT_NV12, av_nv12_frame_->data, av_nv12_frame_->linesize))
			return false;
		pY = av_nv12_frame_->data[0]; iYStride = av_nv12_frame_->linesize[0];
		pUV = av_nv12_frame_->data[1]; iUVStride = av_nv12_frame_->linesize[1];
		break;
	}

	// Each pair of luma rows is followed by a row of interleaved Cb/Cr.
	const int iWidth = out_width_;
	const int iChromaWidth = iWidth / 2;
	for (int iPair = 0; iPair < out_height_ / 2; ++iPair)
	{
		std::uint8_t* pRow = pDest + static_cast<std::size_t>(iPair) * 3 * out_pitch_;
		memcpy(pRow, pY + static_cast<std::ptrdiff_t>(iPair * 2) * iYStride, iWidth);
		memcpy(pRow + out_pitch_, pY + static_cast<std::ptrdiff_t>(iPair * 2 + 1) * iYStride, iWidth);

		std::uint8_t* pChroma = pRow + 2 * out_pitch_;
		if (pUV != nullptr)
		{
			memcpy(pChroma, pUV + static_cast<std::ptrdiff_t>(iPair) * iUVStride, iWidth);
		}
		else
		{
			const std::uint8_t* pURow = pU + static_cast<std::ptrdiff_t>(iPair) * iUStride;
			const std::uint8_t* pVRow = pV + static_cast<std::ptrdiff_t>(iPair) * iVStride;
			for (int i = 0; i < iChromaWidth; ++i)
			{
				pChroma[i * 2] = pURow[i];
				pChroma[i * 2 + 1] = pVRow[i];
			}
		}
	}
	return true;
}

bool MovieDecoder_FFMpeg::SeekToStart()
{
	std::int64_t iStart = av_stream_->start_time != AV_NOPTS_VALUE ? av_stream_->start_time : 0;
	int ret = avcodec::av_seek_frame(av_format_context_, av_stream_->index, iStart, AVSEEK_FLAG_BACKWARD);
	if (ret < 0)
		ret = avcodec::av_seek_frame(av_format_context_, -1, 0, AVSEEK_FLAG_BYTE);
	if (ret < 0)
	{
		LOG->Warn("Couldn't seek to the start of the movie; it won't loop");
		return false;
	}

	avcodec::avcodec_flush_buffers(av_stream_codec_);
	avcodec::av_packet_unref(av_packet_);
	packet_pending_ = false;
	input_eof_ = false;
	base_pts_ = AV_NOPTS_VALUE;
	last_timestamp_ = 0;
	frames_this_pass_ = 0;
	return true;
}

static RString averr_ssprintf(int err, const char* fmt, ...)
{
	ASSERT(err < 0);

	va_list     va;
	va_start(va, fmt);
	RString s = vssprintf(fmt, va);
	va_end(va);

	std::size_t errbuf_size = 512;
	char* errbuf = new char[errbuf_size];
	avcodec::av_strerror(err, errbuf, errbuf_size);
	RString Error = ssprintf("%i: %s", err, errbuf);
	delete[] errbuf;

	return s + " (" + Error + ")";
}

static int AVIORageFile_ReadPacket(void* opaque, std::uint8_t* buf, int buf_size)
{
	RageFile* f = (RageFile*)opaque;
	int n = f->Read(buf, buf_size);
	if (n == 0)
		return AVERROR_EOF;
	return n;
}

static std::int64_t AVIORageFile_Seek(void* opaque, std::int64_t offset, int whence)
{
	RageFile* f = (RageFile*)opaque;
	if (whence == AVSEEK_SIZE)
		return f->GetFileSize();

	if (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END)
	{
		LOG->Trace("Error: unsupported seek whence: %d", whence);
		return -1;
	}

	return f->Seek((int)offset, whence);
}

RString MovieDecoder_FFMpeg::Open(RString sFile)
{
	av_format_context_ = avcodec::avformat_alloc_context();
	if (!av_format_context_)
		return "AVCodec: Couldn't allocate context";

	RageFile* f = new RageFile;

	if (!f->Open(sFile, RageFile::READ))
	{
		RString errorMessage = f->GetError();
		RString error = ssprintf("MovieDecoder_FFMpeg: Error opening \"%s\": %s", sFile.c_str(), errorMessage.c_str());
		delete f;
		return error;
	}

	av_buffer_ = (unsigned char*)avcodec::av_malloc(STEPMANIA_FFMPEG_BUFFER_SIZE);
	av_io_context_ = avcodec::avio_alloc_context(av_buffer_, STEPMANIA_FFMPEG_BUFFER_SIZE, 0, f, AVIORageFile_ReadPacket, nullptr, AVIORageFile_Seek);
	av_format_context_->pb = av_io_context_;
	int ret = avcodec::avformat_open_input(&av_format_context_, sFile.c_str(), nullptr, nullptr);
	if (ret < 0)
		return RString(averr_ssprintf(ret, "AVCodec: Couldn't open \"%s\"", sFile.c_str()));

	ret = avcodec::avformat_find_stream_info(av_format_context_, nullptr);
	if (ret < 0)
		return RString(averr_ssprintf(ret, "AVCodec (%s): Couldn't find codec parameters", sFile.c_str()));

	int stream_idx = avcodec::av_find_best_stream(av_format_context_, avcodec::AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
	if (stream_idx < 0 ||
		static_cast<unsigned int>(stream_idx) >= av_format_context_->nb_streams ||
		av_format_context_->streams[stream_idx] == nullptr)
		return "Couldn't find any video streams";
	av_stream_ = av_format_context_->streams[stream_idx];
	const avcodec::AVCodecParameters* pParams = av_stream_->codecpar;
	if (pParams->codec_id == avcodec::AV_CODEC_ID_NONE)
		return ssprintf("Unsupported codec %08x", pParams->codec_tag);

	RString sError = OpenCodec();
	if (!sError.empty())
		return ssprintf("AVCodec (%s): %s", sFile.c_str(), sError.c_str());

	LOG->Trace("Bitrate: %i", static_cast<int>(av_stream_codec_->bit_rate));
	LOG->Trace("Codec pixel format: %s", avcodec::av_get_pix_fmt_name(av_stream_codec_->pix_fmt));

	const avcodec::AVRational rate = av_stream_->avg_frame_rate.num > 0 ? av_stream_->avg_frame_rate : av_stream_->r_frame_rate;
	if (rate.num > 0 && rate.den > 0)
		frame_duration_ = static_cast<float>(av_q2d(avcodec::av_inv_q(rate)));

	const int iSourceWidth = av_stream_codec_->width;
	const int iSourceHeight = av_stream_codec_->height;
	if (iSourceWidth <= 0 || iSourceHeight <= 0)
		return ssprintf("AVCodec (%s): invalid size %ix%i", sFile.c_str(), iSourceWidth, iSourceHeight);
	source_width_ = iSourceWidth;
	source_height_ = iSourceHeight;

	// Untagged movies: assume HD is BT.709, as players generally do.
	switch (pParams->color_space)
	{
	case avcodec::AVCOL_SPC_BT709:
		bt709_ = true;
		break;
	case avcodec::AVCOL_SPC_BT470BG:
	case avcodec::AVCOL_SPC_SMPTE170M:
	case avcodec::AVCOL_SPC_FCC:
		bt709_ = false;
		break;
	default:
		bt709_ = iSourceWidth >= 1280 || iSourceHeight > 576;
		break;
	}
	full_range_ = pParams->color_range == avcodec::AVCOL_RANGE_JPEG ||
		av_stream_codec_->pix_fmt == avcodec::AV_PIX_FMT_YUVJ420P ||
		av_stream_codec_->pix_fmt == avcodec::AV_PIX_FMT_YUVJ422P ||
		av_stream_codec_->pix_fmt == avcodec::AV_PIX_FMT_YUVJ444P;

	// Scale large movies down to what can actually be seen: enough to cover
	// the whole screen, the most any background fit mode zooms.  Both axes
	// matter; a portrait movie filling a landscape screen is zoomed to the
	// screen's width.
	const ActualVideoModeParams params = DISPLAY->GetActualVideoModeParams();
	double fScreenWidth = std::max(params.width, 1);
	double fScreenHeight = std::max(params.height, 1);
	const int iMaxHeight = g_iMovieMaxHeight.Get();
	const double fTargetHeight = std::max(iMaxHeight > 0 ? iMaxHeight : fScreenHeight, 480.0);
	fScreenWidth *= fTargetHeight / fScreenHeight;
	fScreenHeight = fTargetHeight;
	double fScale = std::min(1.0, std::max(fScreenWidth / iSourceWidth, fScreenHeight / iSourceHeight));

	const int iMaxTextureSize = DISPLAY->GetMaxTextureSize();
	fScale = std::min(fScale, static_cast<double>(iMaxTextureSize) / iSourceHeight);
	fScale = std::min(fScale, static_cast<double>(iMaxTextureSize) / iSourceWidth);
	out_width_ = std::max(1, static_cast<int>(std::lrint(iSourceWidth * fScale)));
	out_height_ = std::max(1, static_cast<int>(std::lrint(iSourceHeight * fScale)));
	if (fScale < 1)
		LOG->Trace("Scaling movie from %ix%i to %ix%i", iSourceWidth, iSourceHeight, out_width_, out_height_);

	return RString();
}

bool MovieDecoder_FFMpeg::OpenCodecContext(const avcodec::AVCodec* pCodec)
{
	FreeCodecContext();

	av_stream_codec_ = avcodec::avcodec_alloc_context3(pCodec);
	if (av_stream_codec_ == nullptr)
		return false;
	if (avcodec::avcodec_parameters_to_context(av_stream_codec_, av_stream_->codecpar) < 0)
	{
		FreeCodecContext();
		return false;
	}

	av_stream_codec_->pkt_timebase = av_stream_->time_base;
	av_stream_codec_->workaround_bugs = 1;
	av_stream_codec_->idct_algo = FF_IDCT_AUTO;
	av_stream_codec_->error_concealment = 3;

	// Decode on several cores (0 = one thread per core).  Small movies, like
	// song banners, don't need it, and every thread costs memory.
	if (av_stream_->codecpar->width * av_stream_->codecpar->height >= 640 * 360)
	{
		av_stream_codec_->thread_count = 0;
		av_stream_codec_->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
	}
	else
	{
		av_stream_codec_->thread_count = 1;
	}

	LOG->Trace("Opening codec %s", pCodec->name);
	int ret = avcodec::avcodec_open2(av_stream_codec_, pCodec, nullptr);
	if (ret < 0)
	{
		LOG->Trace("%s", averr_ssprintf(ret, "Couldn't open codec \"%s\"", pCodec->name).c_str());
		FreeCodecContext();
		return false;
	}
	return true;
}

void MovieDecoder_FFMpeg::FreeCodecContext()
{
	if (av_stream_codec_ != nullptr)
		avcodec::avcodec_free_context(&av_stream_codec_);
}

RString MovieDecoder_FFMpeg::OpenCodec()
{
	ASSERT(av_stream_ != nullptr);
	const avcodec::AVCodecID id = av_stream_->codecpar->codec_id;

#if defined(ANDROID)
	// Software decoding HD video (in either orientation) is too much for many
	// devices.  Smaller movies stay in software: starting a hardware decoder is slow, and
	// there are only so many of them.
	if (g_bMovieHardwareDecoding && av_stream_->codecpar->width * av_stream_->codecpar->height >= 1280 * 720)
	{
		const char* szHardwareDecoder = nullptr;
		switch (id)
		{
		case avcodec::AV_CODEC_ID_H264: szHardwareDecoder = "h264_mediacodec"; break;
		case avcodec::AV_CODEC_ID_HEVC: szHardwareDecoder = "hevc_mediacodec"; break;
		case avcodec::AV_CODEC_ID_VP8: szHardwareDecoder = "vp8_mediacodec"; break;
		case avcodec::AV_CODEC_ID_VP9: szHardwareDecoder = "vp9_mediacodec"; break;
		case avcodec::AV_CODEC_ID_MPEG4: szHardwareDecoder = "mpeg4_mediacodec"; break;
		case avcodec::AV_CODEC_ID_MPEG2VIDEO: szHardwareDecoder = "mpeg2_mediacodec"; break;
		default: break;
		}
		const avcodec::AVCodec* pHardware = szHardwareDecoder ? avcodec::avcodec_find_decoder_by_name(szHardwareDecoder) : nullptr;
		if (pHardware != nullptr)
		{
			static bool bJavaVMSet = false;
			if (!bJavaVMSet)
			{
				avcodec::av_jni_set_java_vm(AndroidGlue::GetJavaVM(), nullptr);
				bJavaVMSet = true;
			}
			if (OpenCodecContext(pHardware))
				return RString();
			LOG->Info("Hardware decoder %s unavailable; decoding in software", szHardwareDecoder);
		}
	}
#endif

	const avcodec::AVCodec* pCodec = avcodec::avcodec_find_decoder(id);
	if (pCodec == nullptr)
		return ssprintf("Couldn't find decoder %i", id);
	if (!OpenCodecContext(pCodec))
		return ssprintf("Couldn't open codec \"%s\"", pCodec->name);
	return RString();
}

void MovieDecoder_FFMpeg::Close()
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		quit_ = true;
	}
	cond_.notify_all();
	if (thread_.joinable())
		thread_.join();

	if (av_sws_context_ != nullptr)
	{
		avcodec::sws_freeContext(av_sws_context_);
		av_sws_context_ = nullptr;
	}
	avcodec::av_frame_free(&av_nv12_frame_);
	avcodec::av_frame_free(&av_frame_);
	avcodec::av_packet_free(&av_packet_);
	FreeCodecContext();
	av_stream_ = nullptr;

	if (av_format_context_ != nullptr)
		avcodec::avformat_close_input(&av_format_context_);
}

MovieTexture_FFMpeg::MovieTexture_FFMpeg(RageTextureID ID) :
	MovieTexture_Generic(ID, new MovieDecoder_FFMpeg)
{
}

RageMovieTexture* RageMovieTextureDriver_FFMpeg::Create(RageTextureID ID, RString& sError)
{
	MovieTexture_FFMpeg* pRet = new MovieTexture_FFMpeg(ID);
	sError = pRet->Init();
	if (!sError.empty())
		SAFE_DELETE(pRet);
	return pRet;
}

REGISTER_MOVIE_TEXTURE_CLASS(FFMpeg);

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
