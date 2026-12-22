/*
 * Copyright (c) 2013 Extrems <metaradil@gmail.com>
 *
 * This file is part of Not64.
 *
 * Not64 is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * Not64 is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with Not64; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */

#include "../main/winlnxdefs.h"
#include <gccore.h>
#include <string.h>
#include <math.h>
#include <aesndlib.h>

#include "AudioPlugin.h"
#include "Audio_#1.1.h"
#include "../main/timers.h"
#include "../main/wii64config.h"
#include "stretch.h"
#ifdef DOLPHIN_LOG
#include "../main/dolphin_log.h"

// A running hash of the samples the game hands over, logged every 256
//   buffers: a change to the audio emulation that keeps the output shows
//   the same hashes (in a game that runs the same every time)
static void log_audio_hash(const char *stream, unsigned int length)
{
	static uint32_t hash = 2166136261u, buffers = 0;
	unsigned int i;
	for (i = 0; i < length; i++)
		hash = (hash ^ (unsigned char)stream[i]) * 16777619u;
	if ((++buffers & 255) == 0)
		dlog("audio %u buffers hash %08x", buffers, hash);
}
#endif

AUDIO_INFO AudioInfo;
extern float VILimit;
#define DEFAULT_FREQUENCY 33600
#define MIN_FREQUENCY 4000
#define MAX_FREQUENCY 96000
#ifdef USE_EXPANSION
#define AI_RDRAM_SIZE 0x800000
#else
#define AI_RDRAM_SIZE 0x400000
#endif
#define BUFFER_SIZE (DSP_STREAMBUFFER_SIZE * 64)
static char buffer[BUFFER_SIZE] ATTRIBUTE_ALIGN(32);	// DMA'd by the DSP
static const char *end_ptr = buffer + BUFFER_SIZE;
static char *write_ptr, *read_ptr;
static int buffered;
static unsigned int freq;
static AESNDPB *voice;
// Played when the game is behind: a gap rather than the last chunk again
static char silence[DSP_STREAMBUFFER_SIZE] ATTRIBUTE_ALIGN(32);
static unsigned int underruns;

char audioEnabled;
// "Audio Sync": follow the emulation's speed by time-stretching (the pitch
//   stays); off, the samples are played as they come
char scalePitch;

static void aesnd_callback(AESNDPB *pb, uint32_t state)
{
	if (state == VOICE_STATE_STREAM) {
		if (buffered >= DSP_STREAMBUFFER_SIZE) {
			AESND_SetVoiceBuffer(pb, read_ptr, DSP_STREAMBUFFER_SIZE);
			read_ptr += DSP_STREAMBUFFER_SIZE;
			if (read_ptr >= end_ptr)
				read_ptr = buffer;
			buffered -= DSP_STREAMBUFFER_SIZE;
		} else {
			AESND_SetVoiceBuffer(pb, silence, DSP_STREAMBUFFER_SIZE);
			underruns++;
		}
	}
}

// Queue samples for the DSP: all of them, or none if they don't fit
static void ring_write(const char *stream, unsigned int length)
{
	uint32_t level = IRQ_Disable();
	if (length > 0 && buffered + (int)length < BUFFER_SIZE) {
		do {
			unsigned int size = MIN((unsigned int)(end_ptr - write_ptr), length);
			memcpy(write_ptr, stream, size);
			stream += size;
			length -= size;

			write_ptr += size;
			if (write_ptr >= end_ptr)
				write_ptr = buffer;
			buffered += size;
		} while (length > 0);
	}
	IRQ_Restore(level);
}

#define STRETCH_TARGET_FILL 0.1f	// seconds queued, in the stretcher and for the DSP
#define STRETCH_DEADBAND 0.04f		// seconds either side of the target left alone
static unsigned int st_freq;
static float st_speed = 1.0f, st_tempo = 1.0f;

static void ring_write_frames(const int16_t *frames, int count)
{
	ring_write((const char *)frames, count * 4);
}

// The tempo: the emulation's speed (VI/s against the limit, smoothed), and
//   faster or slower by up to a quarter when the queue strays from
//   STRETCH_TARGET_FILL (the speed is measured every half second, and lags).
//   Audio comes a frame at a time, so the queue always wavers: close to full
//   speed and within the deadband the input is played as it is
static float stretch_tempo(void)
{
	float speed = 1.0f, fill, err, tempo;
	if (VILimit > 0.0f && Timers.vis > 0.0f)
		speed = Timers.vis / VILimit;
	if (speed > 4.0f) speed = 4.0f;
	st_speed += 0.03f * (speed - st_speed);

	fill = (float)(buffered + stretch_queued() * 4) / (float)(freq * 4) - STRETCH_TARGET_FILL;
	if (fill > STRETCH_DEADBAND) err = fill - STRETCH_DEADBAND;
	else if (fill < -STRETCH_DEADBAND) err = fill + STRETCH_DEADBAND;
	else err = 0.0f;
	err /= STRETCH_TARGET_FILL - STRETCH_DEADBAND;
	if (err > 1.0f) err = 1.0f;
	if (err < -1.0f) err = -1.0f;
	tempo = (fabsf(st_speed - 1.0f) < 0.02f) ? 1.0f : st_speed;
	tempo *= 1.0f + 0.25f * err;
	if (fabsf(tempo - 1.0f) < 0.004f) tempo = 1.0f;
	if (tempo < 0.5f) tempo = 0.5f;
	if (tempo > 2.0f) tempo = 2.0f;
	return tempo;
}

static void stretch_audio(const char *stream, unsigned int length)
{
	if (freq == 0) {	// No rate set yet
		ring_write(stream, length);
		return;
	}
	if (st_freq != freq) {
		// A new sample rate: what's held goes out as it is
		stretch_flush(ring_write_frames);
		stretch_setup(freq);
		st_freq = freq;
	}
	st_tempo = stretch_tempo();
	stretch_write((const int16_t *)stream, length / 4, st_tempo, ring_write_frames);
}

static void reset_buffer(void)
{
	write_ptr = buffer;
	read_ptr = buffer;
	buffered = 0;
	stretch_reset();
	st_speed = st_tempo = 1.0f;
}

EXPORT void CALL AiDacrateChanged(int SystemType)
{
	// Only the low 14 bits of the register exist
	unsigned int dacrate = (*AudioInfo.AI_DACRATE_REG & 0x3FFF) + 1;

	switch (SystemType) {
		case SYSTEM_NTSC:
			freq = 48681812 / dacrate;
			break;
		case SYSTEM_PAL:
			freq = 49656530 / dacrate;
			break;
		case SYSTEM_MPAL:
			freq = 48628316 / dacrate;
			break;
		default:
			freq = DEFAULT_FREQUENCY;
	}
	if (freq < MIN_FREQUENCY) freq = MIN_FREQUENCY;
	if (freq > MAX_FREQUENCY) freq = MAX_FREQUENCY;
	
	AESND_SetVoiceFrequency(voice, freq);
}

EXPORT void CALL AiLenChanged(void)
{
	if (audioEnabled) {
		// Mask like the hardware does, and stay inside RDRAM
		unsigned int addr = *AudioInfo.AI_DRAM_ADDR_REG & 0xFFFFF8;
		unsigned int length = *AudioInfo.AI_LEN_REG & 0x3FFF8;
		if (addr >= AI_RDRAM_SIZE)
			length = 0;
		else if (length > AI_RDRAM_SIZE - addr)
			length = AI_RDRAM_SIZE - addr;
		char *stream = AudioInfo.RDRAM + addr;
#ifdef DOLPHIN_LOG
		log_audio_hash(stream, length);
#endif
		
		// The voice plays at the game's rate: the pitch never changes
		if (scalePitch)
			stretch_audio(stream, length);
		else
			ring_write(stream, length);
#ifdef DOLPHIN_LOG
		{
			static unsigned int calls;
			if ((++calls & 63) == 0)
				dlog("audio sync speed %.3f tempo %.3f fill %d ms underruns %u",
				     st_speed, st_tempo, (int)((buffered + stretch_queued() * 4) * 1000.0f / (freq * 4)), underruns);
		}
#endif
	}
}

EXPORT void CALL CloseDLL(void)
{
	AESND_FreeVoice(voice);
	voice = NULL;
}

EXPORT BOOL CALL InitiateAudio(AUDIO_INFO Audio_Info)
{
	AudioInfo = Audio_Info;
	AESND_Init();
	
	voice = AESND_AllocateVoice(aesnd_callback);
	if (voice == NULL) return FALSE;
	
	AESND_SetVoiceFormat(voice, VOICE_STEREO16);
	AESND_SetVoiceStream(voice, true);
	
	return TRUE;
}

EXPORT void CALL RomOpen(void)
{
	reset_buffer();
	AESND_SetVoiceStop(voice, false);
}

EXPORT void CALL RomClosed(void)
{
	AESND_SetVoiceStop(voice, true);
}

EXPORT void CALL ProcessAlist(void)
{
}

void pauseAudio(void)
{
	AESND_SetVoiceLoop(voice, false);
	AESND_SetVoiceMute(voice, true);
}

void resumeAudio(void)
{
	AESND_SetVoiceFrequency(voice, freq);
	// An underrun plays silence (aesnd_callback), not the last chunk again
	AESND_SetVoiceLoop(voice, false);
	AESND_SetVoiceMute(voice, !audioEnabled);
	// The speed measured before the pause means nothing now
	st_speed = 1.0f;
}
