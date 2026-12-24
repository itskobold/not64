/**
 * Not64 - stretch.c
 * Time-stretching of 16-bit stereo audio at the same pitch (WSOLA).
 *
 * The output is the input cut into sequences of about 40 ms, each from where
 * it best continues the one before: the best match of the last sequence's
 * 8 ms tail within a 15 ms seek window (normalized correlation of mono
 * sums), cross-faded over those 8 ms. The input then advances by the tempo
 * times what was output. At a tempo of 1 the best continuation is the input
 * itself, and the output is the input, sample for sample.
**/

#include <string.h>
#include <math.h>
#include "stretch.h"

#define FIFO_FRAMES 16384
#define MAX_SEQ     (STRETCH_MAX_FREQ * 40 / 1000)
#define MAX_OVERLAP (STRETCH_MAX_FREQ * 8 / 1000)

#ifdef HW_RVL
#include "../gc_memory/MEM2.h"
typedef struct {
	int16_t fifo[FIFO_FRAMES * 2];
	int16_t out_buf[MAX_SEQ * 2];
	int16_t mid[MAX_OVERLAP * 2];	// the tail of the last sequence
	float   midMono[MAX_OVERLAP];
} StretchBufs;
_Static_assert(sizeof(StretchBufs) <= AUDIOSTRETCH_SIZE, "StretchBufs exceeds AUDIOSTRETCH_SIZE");
#define st_bufs ((StretchBufs *)AUDIOSTRETCH_LO)
#define fifo    (st_bufs->fifo)
#define out_buf (st_bufs->out_buf)
#define mid     (st_bufs->mid)
#define midMono (st_bufs->midMono)
#else
static int16_t fifo[FIFO_FRAMES * 2];
static int16_t out_buf[MAX_SEQ * 2];
static int16_t mid[MAX_OVERLAP * 2];	// the tail of the last sequence
static float midMono[MAX_OVERLAP];
#endif
static int avail;						// frames in fifo
static int seq, seek, overlap;
static int haveMid;
static double skip;						// the part of a frame still to advance

void stretch_reset(void)
{
	avail = 0;
	haveMid = 0;
	skip = 0.0;
}

void stretch_setup(unsigned int freq)
{
	if (freq > STRETCH_MAX_FREQ) freq = STRETCH_MAX_FREQ;
	seq = freq * 40 / 1000;
	seek = freq * 15 / 1000;
	overlap = freq * 8 / 1000;
	if (overlap < 1) overlap = 1;
	if (seek < 1) seek = 1;
	if (seq < 2 * overlap) seq = 2 * overlap;
	stretch_reset();
}

int stretch_queued(void)
{
	return avail;
}

static void consume(int frames)
{
	if (frames > avail) frames = avail;
	avail -= frames;
	memmove(fifo, fifo + frames * 2, avail * 4);
}

static void set_mid(const int16_t *src)
{
	int i;
	memcpy(mid, src, overlap * 4);
	for (i = 0; i < overlap; i++)
		midMono[i] = (float)(mid[i * 2] + mid[i * 2 + 1]);
}

// Normalized correlation of the tail with the input from frame off, over
//   every step-th frame
static float corr_at(const int16_t *in, int off, int step)
{
	const int16_t *x = in + off * 2;
	float c = 0.0f, e = 1.0f;
	int i;
	for (i = 0; i < overlap; i += step) {
		float v = (float)(x[i * 2] + x[i * 2 + 1]);
		c += midMono[i] * v;
		e += v * v;
	}
	return c / sqrtf(e);
}

// Where in the seek window the input best continues the last sequence:
//   every second offset over every second frame, then around the best in full
static int best_offset(const int16_t *in)
{
	int off, best = 0, lo, hi;
	float c, bestCorr = -1e30f;
	for (off = 0; off < seek; off += 2) {
		c = corr_at(in, off, 2);
		if (c > bestCorr) { bestCorr = c; best = off; }
	}
	lo = (best >= 2) ? best - 2 : 0;
	hi = (best + 2 < seek) ? best + 2 : seek - 1;
	bestCorr = -1e30f;
	for (off = lo; off <= hi; off++) {
		c = corr_at(in, off, 1);
		if (c > bestCorr) { bestCorr = c; best = off; }
	}
	return best;
}

// Outputs every sequence the input held is enough for
static void process(float tempo, stretch_out_t out)
{
	for (;;) {
		int need, advance, b, i;
		const int16_t *x;

		if (!haveMid) {
			// The first tail fades into itself: it is the start of the input
			if (avail < overlap) return;
			set_mid(fifo);
			haveMid = 1;
		}

		advance = (int)(skip + tempo * (seq - overlap)) + 1;
		need = seek + seq;
		if (advance > need) need = advance;
		if (avail < need) return;

		// At full speed the input continues itself (a search can pick
		//   another period of a steady tone, or round differently)
		b = (tempo == 1.0f) ? 0 : best_offset(fifo);
		x = fifo + b * 2;
		for (i = 0; i < overlap * 2; i += 2) {
			int w = i >> 1;
			out_buf[i]     = (mid[i]     * (overlap - w) + x[i]     * w) / overlap;
			out_buf[i + 1] = (mid[i + 1] * (overlap - w) + x[i + 1] * w) / overlap;
		}
		memcpy(out_buf + overlap * 2, x + overlap * 2, (seq - 2 * overlap) * 4);
		out(out_buf, seq - overlap);
		set_mid(x + (seq - overlap) * 2);

		skip += tempo * (seq - overlap);
		advance = (int)skip;
		skip -= advance;
		consume(advance);
	}
}

void stretch_write(const int16_t *frames, int count, float tempo, stretch_out_t out)
{
	if (tempo < 0.25f) tempo = 0.25f;
	if (tempo > 4.0f) tempo = 4.0f;
	while (count > 0) {
		// Each pass leaves less than a sequence, a seek and an advance held
		int n = FIFO_FRAMES - avail;
		if (n > count) n = count;
		memcpy(fifo + avail * 2, frames, n * 4);
		avail += n;
		frames += n * 2;
		count -= n;
		process(tempo, out);
	}
}

void stretch_flush(stretch_out_t out)
{
	// The tail stands for the start of what's held
	if (haveMid)
		out(mid, overlap);
	if (avail > overlap)
		out(fifo + overlap * 2, avail - overlap);
	else if (!haveMid && avail > 0)
		out(fifo, avail);
	stretch_reset();
}
