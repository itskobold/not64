/****************************************************************************
 * GC Zip Extension
 *
 * GC DVD Zip File Loader.
 *
 * The idea here is not to support every zip file on the planet!
 * The unzip routine will simply unzip the first file in the zip archive.
 *
 * For maximum compression, I'd recommend using 7Zip,
 *	7za a -tzip -mx=9 rom.zip rom.smc
 ****************************************************************************/

#include <gccore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "gczip.h"

	int zipoffset = 0;
	z_stream zs;

    


int inflate_init(PKZIPHEADER* pkzip){
	/*** Prepare the zip stream ***/
	zipoffset = sizeof(PKZIPHEADER) + bswap16(pkzip->filenameLength) + bswap16(pkzip->extraDataLength);

	memset(&zs, 0, sizeof(z_stream));
	zs.zalloc = Z_NULL;
	zs.zfree = Z_NULL;
	zs.opaque = Z_NULL;
	zs.avail_in = 0;
	zs.next_in = Z_NULL;
	return inflateInit2(&zs, -MAX_WBITS);
}

/* Inflate one chunk of compressed input into dst, writing at most dst_capacity
 * bytes. Returns the number of bytes produced (possibly 0), or -1 on a corrupt
 * stream or when the data would not fit in dst_capacity. */
int inflate_chunk(void* dst, int dst_capacity, void* src, int length){
	int res, produced;

	// The local header (name + extra field) may span several input chunks
	if(zipoffset >= length){
		zipoffset -= length;
		return 0;
	}
	if(dst_capacity < 0) return -1;

	zs.avail_in = (length - zipoffset);
	zs.next_in = ((unsigned char*)src + zipoffset);
	zs.avail_out = dst_capacity;
	zs.next_out = dst;
	zipoffset = 0;

	/*** Now inflate until the input buffer is exhausted ***/
	do {
		res = inflate(&zs, Z_NO_FLUSH);
		if(res == Z_STREAM_END) {
			inflateEnd(&zs);
			break;
		}
		if(res != Z_OK) {
			// Corrupt data, or Z_BUF_ERROR with no room left: the stream
			// is larger than the header claims
			inflateEnd(&zs);
			return -1;
		}
	} while(zs.avail_in > 0);

	produced = dst_capacity - zs.avail_out;
	return produced;
}
