#ifndef SAVE_SNAPSHOT_H
#define SAVE_SNAPSHOT_H
#ifdef __cplusplus
extern "C" {
#endif
/* The picture on the TV (xfb: the XFB the VI shows, YUYV) as a 320x240 PNG at path; 1 if written. */
int SaveSnapshotPNG(const char *path, const void *xfb, int fbWidth, int xfbHeight);
/* out = <saveDir>/<ROM file name without extension>.png; 1 if it fit. */
int SaveSnapshotPath(char *out, int outSize, const char *saveDir, const char *romPath);
#ifdef __cplusplus
}
#endif
#endif
