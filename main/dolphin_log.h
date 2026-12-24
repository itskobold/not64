/**
 * Not64 - dolphin_log.h
 * Debug logging for the Dolphin test harness (tools/dolphin). Built only with
 * `make DOLPHIN_LOG=1`, which also defines DOLPHIN_LOG.
 *
 * dlog() writes a line to the IPL UART (EXI channel 0, device 1), which Dolphin
 * logs as OSREPORT in Logs/dolphin.log. dlog_init() also sends stdout and
 * stderr there. On a real Wii the UART has no listener and the output is lost.
**/

#ifndef DOLPHIN_LOG_H
#define DOLPHIN_LOG_H

#ifdef __cplusplus
extern "C" {
#endif

void dlog_init(void);
void dlog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
unsigned int dlog_vi_count(void);

#ifdef __cplusplus
}
#endif

#endif // DOLPHIN_LOG_H
