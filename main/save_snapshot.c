/* save_snapshot.c: the game's picture as a PNG beside its saves, for a loader's game preview
   (WiiFlow shows <save folder>/<ROM name>.png for the game). */
#include <gccore.h>
#include <zlib.h>
#include <stdio.h>
#include <string.h>
#include "save_snapshot.h"

#define SNAP_W 320
#define SNAP_H 240

static int put_u32(FILE *f, u32 v)
{
	u8 b[4] = { (u8)(v >> 24), (u8)(v >> 16), (u8)(v >> 8), (u8)v };
	return fwrite(b, 1, 4, f) == 4;
}

static int put_chunk(FILE *f, const char *type, const u8 *data, u32 len)
{
	u32 crc = crc32(0, (const Bytef *)type, 4);
	if(len) crc = crc32(crc, data, len);
	return put_u32(f, len) && fwrite(type, 1, 4, f) == 4 &&
		(len == 0 || fwrite(data, 1, len, f) == len) && put_u32(f, crc);
}

static u8 clamp8(int v) { return v < 0 ? 0 : (v > 255 ? 255 : (u8)v); }

/* The picture being shown on the TV (the XFB the VI scans out, YUYV) as a 320x240 PNG at path.
   Small memory use: a zlib stream with a 512-byte window, one row and a 2 KB output buffer.
   Returns 1 if the file was written. */
int SaveSnapshotPNG(const char *path, const void *xfb, int fbWidth, int xfbHeight)
{
	if(path == NULL || xfb == NULL || fbWidth < SNAP_W || xfbHeight < SNAP_H)
		return 0;
	/* read the XFB uncached: the GPU's copy bypasses the CPU's cache */
	const u32 *src = (const u32 *)(((u32)xfb & 0x3FFFFFFF) | 0xC0000000);
	const int pairsPerLine = fbWidth / 2;

	FILE *f = fopen(path, "wb");
	if(f == NULL)
		return 0;
	static const u8 sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
	u8 ihdr[13] = { 0, 0, SNAP_W >> 8, SNAP_W & 0xFF, 0, 0, SNAP_H >> 8, SNAP_H & 0xFF, 8, 2, 0, 0, 0 };
	int ok = fwrite(sig, 1, 8, f) == 8 && put_chunk(f, "IHDR", ihdr, 13);

	static u8 row[1 + SNAP_W * 3];
	static u8 out[2048];
	z_stream zs;
	memset(&zs, 0, sizeof(zs));
	if(ok && deflateInit2(&zs, 6, Z_DEFLATED, 9, 1, Z_DEFAULT_STRATEGY) != Z_OK)
		ok = 0;
	for(int y = 0; ok && y <= SNAP_H; ++y)
	{
		int flush = Z_NO_FLUSH;
		if(y < SNAP_H)
		{
			/* box filter: this output row covers source rows sy0..sy1-1, each pixel two source pixels */
			int sy0 = y * xfbHeight / SNAP_H, sy1 = (y + 1) * xfbHeight / SNAP_H;
			if(sy1 <= sy0) sy1 = sy0 + 1;
			row[0] = 0;// filter: none
			for(int x = 0; x < SNAP_W; ++x)
			{
				int sx = x * pairsPerLine / SNAP_W;// one YUYV pair = two pixels
				int r = 0, g = 0, b = 0, n = 0;
				for(int sy = sy0; sy < sy1; ++sy)
				{
					u32 p = src[sy * pairsPerLine + sx];
					int y0 = (p >> 24) & 0xFF, cb = ((p >> 16) & 0xFF) - 128, y1 = (p >> 8) & 0xFF, cr = (p & 0xFF) - 128;
					int c = ((y0 + y1) >> 1) - 16;
					r += (298 * c + 409 * cr + 128) >> 8;
					g += (298 * c - 100 * cb - 208 * cr + 128) >> 8;
					b += (298 * c + 516 * cb + 128) >> 8;
					++n;
				}
				row[1 + x * 3] = clamp8(r / n);
				row[2 + x * 3] = clamp8(g / n);
				row[3 + x * 3] = clamp8(b / n);
			}
			zs.next_in = row;
			zs.avail_in = sizeof(row);
		}
		else
			flush = Z_FINISH;
		int ret;
		do
		{
			zs.next_out = out;
			zs.avail_out = sizeof(out);
			ret = deflate(&zs, flush);
			if(ret == Z_STREAM_ERROR) { ok = 0; break; }
			u32 have = sizeof(out) - zs.avail_out;
			if(have && !put_chunk(f, "IDAT", out, have)) { ok = 0; break; }
		} while(zs.avail_out == 0 || (flush == Z_FINISH && ret != Z_STREAM_END));
	}
	deflateEnd(&zs);
	ok = ok && put_chunk(f, "IEND", NULL, 0);
	if(fclose(f) != 0)
		ok = 0;
	if(!ok)
		remove(path);
	return ok;
}

/* <save dir>/<ROM file name without extension>.png */
int SaveSnapshotPath(char *out, int outSize, const char *saveDir, const char *romPath)
{
	if(saveDir == NULL || romPath == NULL || romPath[0] == '\0')
		return 0;
	const char *base = strrchr(romPath, '/');
	base = base ? base + 1 : romPath;
	char name[256];
	snprintf(name, sizeof(name), "%s", base);
	char *dot = strrchr(name, '.');
	if(dot && dot != name)
		*dot = '\0';
	int len = strlen(saveDir);
	int n = snprintf(out, outSize, "%s%s%s.png", saveDir, (len && saveDir[len - 1] == '/') ? "" : "/", name);
	return n > 0 && n < outSize;
}
