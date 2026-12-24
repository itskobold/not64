/**
 * Not64 - stretch.h
 * Time-stretching of 16-bit stereo audio at the same pitch (WSOLA), for
 * playing a game's sound at the emulation's speed.
**/

#ifndef STRETCH_H
#define STRETCH_H

#include <stdint.h>

// Receives finished output frames (interleaved 16-bit stereo)
typedef void (*stretch_out_t)(const int16_t *frames, int count);

// Sets the sample rate (up to STRETCH_MAX_FREQ) and empties the stretcher
void stretch_setup(unsigned int freq);
// Empties the stretcher
void stretch_reset(void);
// Frames held, not yet output
int stretch_queued(void);
// Takes count frames, and outputs what they complete at the tempo: below 1
//   the sound lasts longer, above 1 shorter. At exactly 1 the output is the
//   input, sample for sample, behind by what the stretcher holds
void stretch_write(const int16_t *frames, int count, float tempo, stretch_out_t out);
// Outputs what the stretcher holds as it is, and empties it
void stretch_flush(stretch_out_t out);

#define STRETCH_MAX_FREQ 96000

#endif
