// Desktop build of the Music Player (UI only): stand-in for libfdk-aac, which the device
// links from workspace/all/musicplayer/include/fdk_aac/lib (an aarch64 .so) and Homebrew
// does not ship by default. A silent decoder: it frames the input like the real one
// (ADTS frames by their header, raw access units one per Fill) and returns 1024 frames
// of silence per AAC frame with the stream's sample rate and channel count, so AAC/M4A
// files and AAC radio streams run through the player at real-time pace (the owner's
// clock, buffering and state work) and nothing is decoded. Output is silence anyway on
// the desktop (SDL dummy audio driver), so only the visualizer sees the difference.
#include <stdlib.h>
#include <string.h>
#include <src/aacdecoder_lib.h>

#define STUB_FRAME 1024
#define STUB_BUF (64 * 1024)

struct AAC_DECODER_INSTANCE {
	int raw; // TT_MP4_RAW: one access unit per Fill; else ADTS
	int sample_rate;
	int channels; // as coded (output is capped at 2, AAC_PCM_MAX_OUTPUT_CHANNELS)
	size_t len;
	UCHAR buf[STUB_BUF];
	CStreamInfo info;
};

static const int stub_rates[16] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050,
								   16000, 12000, 11025, 8000, 7350, 0, 0, 0};

HANDLE_AACDECODER aacDecoder_Open(TRANSPORT_TYPE transportFmt, UINT nrOfLayers) {
	(void)nrOfLayers;
	HANDLE_AACDECODER self = calloc(1, sizeof(*self));
	if (!self)
		return NULL;
	self->raw = transportFmt == TT_MP4_RAW;
	self->sample_rate = 44100;
	self->channels = 2;
	return self;
}

void aacDecoder_Close(HANDLE_AACDECODER self) {
	free(self);
}

// AAC_TPDEC_CLEAR_BUFFER drops the queued input, as the radio's resync relies on
AAC_DECODER_ERROR aacDecoder_SetParam(const HANDLE_AACDECODER self, const AACDEC_PARAM param, const INT value) {
	if (!self)
		return AAC_DEC_INVALID_HANDLE;
	if (param == AAC_TPDEC_CLEAR_BUFFER && value)
		self->len = 0;
	return AAC_DEC_OK;
}

AAC_DECODER_ERROR aacDecoder_GetFreeBytes(const HANDLE_AACDECODER self, UINT* pFreeBytes) {
	if (!self)
		return AAC_DEC_INVALID_HANDLE;
	*pFreeBytes = (UINT)(STUB_BUF - self->len);
	return AAC_DEC_OK;
}

// AudioSpecificConfig: 5 bits object type, 4 bits sampling frequency index, 4 bits
// channel configuration
AAC_DECODER_ERROR aacDecoder_ConfigRaw(HANDLE_AACDECODER self, UCHAR* conf[], const UINT length[]) {
	if (!self)
		return AAC_DEC_INVALID_HANDLE;
	if (conf && conf[0] && length && length[0] >= 2) {
		int index = ((conf[0][0] & 7) << 1) | (conf[0][1] >> 7);
		int channels = (conf[0][1] >> 3) & 15;
		if (stub_rates[index])
			self->sample_rate = stub_rates[index];
		if (channels > 0)
			self->channels = channels;
	}
	return AAC_DEC_OK;
}

// like the real decoder: copies what fits into its buffer from the unread tail of
// pBuffer[0] (bufferSize - *bytesValid onwards) and lowers *bytesValid by that much
AAC_DECODER_ERROR aacDecoder_Fill(HANDLE_AACDECODER self, UCHAR* pBuffer[], const UINT bufferSize[], UINT* bytesValid) {
	if (!self)
		return AAC_DEC_INVALID_HANDLE;
	if (!pBuffer || !pBuffer[0] || !bufferSize || !bytesValid || bytesValid[0] > bufferSize[0])
		return AAC_DEC_OK;
	size_t take = bytesValid[0];
	if (take > STUB_BUF - self->len)
		take = STUB_BUF - self->len;
	memcpy(self->buf + self->len, pBuffer[0] + (bufferSize[0] - bytesValid[0]), take);
	self->len += take;
	bytesValid[0] -= (UINT)take;
	return AAC_DEC_OK;
}

static void stub_consume(HANDLE_AACDECODER self, size_t n) {
	if (n >= self->len) {
		self->len = 0;
		return;
	}
	memmove(self->buf, self->buf + n, self->len - n);
	self->len -= n;
}

AAC_DECODER_ERROR aacDecoder_DecodeFrame(HANDLE_AACDECODER self, INT_PCM* pTimeData, const INT timeDataSize, const UINT flags) {
	(void)flags;
	if (!self)
		return AAC_DEC_INVALID_HANDLE;
	int frame_bytes;
	if (self->raw) {
		if (!self->len)
			return AAC_DEC_NOT_ENOUGH_BITS;
		frame_bytes = (int)self->len;
		stub_consume(self, self->len);
	} else {
		// find the 12-bit ADTS syncword (0xFFF, layer 0)
		size_t at = 0;
		while (at + 1 < self->len && !(self->buf[at] == 0xFF && (self->buf[at + 1] & 0xF6) == 0xF0))
			at++;
		stub_consume(self, at);
		if (self->len < 7)
			return AAC_DEC_NOT_ENOUGH_BITS;
		const UCHAR* h = self->buf;
		frame_bytes = ((h[3] & 3) << 11) | (h[4] << 3) | (h[5] >> 5);
		int index = (h[2] >> 2) & 15;
		int channels = ((h[2] & 1) << 2) | (h[3] >> 6);
		if (frame_bytes < 7 || !stub_rates[index]) {
			stub_consume(self, 1);
			return AAC_DEC_TRANSPORT_SYNC_ERROR;
		}
		if (self->len < (size_t)frame_bytes)
			return AAC_DEC_NOT_ENOUGH_BITS;
		self->sample_rate = stub_rates[index];
		if (channels > 0)
			self->channels = channels;
		stub_consume(self, (size_t)frame_bytes);
	}
	int out_channels = self->channels > 2 ? 2 : self->channels;
	int samples = STUB_FRAME * out_channels;
	if (pTimeData && timeDataSize > 0)
		memset(pTimeData, 0, sizeof(INT_PCM) * (size_t)(samples < timeDataSize ? samples : timeDataSize));
	CStreamInfo* info = &self->info;
	info->sampleRate = self->sample_rate;
	info->aacSampleRate = self->sample_rate;
	info->frameSize = STUB_FRAME;
	info->aacSamplesPerFrame = STUB_FRAME;
	info->numChannels = out_channels;
	info->aacNumChannels = self->channels;
	info->channelConfig = self->channels;
	info->aot = AOT_AAC_LC;
	info->bitRate = (int)((long long)frame_bytes * 8 * self->sample_rate / STUB_FRAME);
	info->numTotalBytes += (UINT)frame_bytes;
	info->numTotalAccessUnits++;
	return AAC_DEC_OK;
}

CStreamInfo* aacDecoder_GetStreamInfo(HANDLE_AACDECODER self) {
	return self ? &self->info : NULL;
}
