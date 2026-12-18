/**
 * Not64 - dolphin_log.c
 * Debug logging for the Dolphin test harness: see dolphin_log.h.
**/

#include <gccore.h>
#include <ogc/exi.h>
#include <sys/iosupport.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include "dolphin_log.h"

// The IPL's UART: a write command, then the bytes, four at a time
static void uart_send(const char *s, int len)
{
	u32 level = IRQ_Disable();
	u32 cmd = 0xA0010000;
	if (!EXI_Lock(EXI_CHANNEL_0, EXI_DEVICE_1, NULL))
	{
		IRQ_Restore(level);
		return;
	}
	EXI_Select(EXI_CHANNEL_0, EXI_DEVICE_1, EXI_SPEED8MHZ);
	EXI_Imm(EXI_CHANNEL_0, &cmd, 4, EXI_WRITE, NULL);
	EXI_Sync(EXI_CHANNEL_0);
	while (len > 0)
	{
		u32 w = 0;
		int n = (len < 4) ? len : 4;
		for (int i = 0; i < n; i++)
			((u8*)&w)[i] = (s[i] == '\n') ? '\r' : s[i];
		EXI_Imm(EXI_CHANNEL_0, &w, n, EXI_WRITE, NULL);
		EXI_Sync(EXI_CHANNEL_0);
		s += n;
		len -= n;
	}
	EXI_Deselect(EXI_CHANNEL_0);
	EXI_Unlock(EXI_CHANNEL_0);
	IRQ_Restore(level);
}

static ssize_t uart_write_r(struct _reent *r, void *fd, const char *ptr, size_t len)
{
	uart_send(ptr, len);
	return len;
}

static devoptab_t dotab_uart;

void dlog(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	if (n > (int)sizeof(buf) - 2)
		n = sizeof(buf) - 2;
	buf[n++] = '\n';
	uart_send(buf, n);
}

void dlog_init(void)
{
	memset(&dotab_uart, 0, sizeof(dotab_uart));
	dotab_uart.name = "stdout";
	dotab_uart.write_r = uart_write_r;
	devoptab_list[STD_OUT] = &dotab_uart;
	devoptab_list[STD_ERR] = &dotab_uart;
	setvbuf(stdout, NULL, _IONBF, 0);
	dlog("dlog: not64 logging to Dolphin");
}
