/****************************************************************************************
* timers.c - timer functions borrowed from mupen64 and mupen64plus, modified by sepp256
****************************************************************************************/

#include <stdio.h>
#include "winlnxdefs.h"
#include <ogc/lwp_watchdog.h>	// gettime, ticks_to_*: libogc-rice's ogc/timesupp.h
#include <ogc/lwp_watchdog.h>
#include "rom.h"
#include "timers.h"
#include "../r4300/r4300.h"
#include "../gui/DEBUG.h"
#ifdef DOLPHIN_LOG
#include "dolphin_log.h"
#endif

timers Timers = {0.0, 0.0, 0, 1, 0, 100};
float VILimit = 60.0;
double VILimitMicroseconds = 1000000.0/60.0;

float GetVILimit(void)
{
	switch (ROM_HEADER.Country_code&0xFF)
	{
		// PAL codes
		case 0x44:
		case 0x46:
		case 0x49:
		case 0x50:
		case 0x53:
		case 0x55:
		case 0x58:
		case 0x59:
			return 50.0;
			break;

		// NTSC codes
		case 0x37:
		case 0x41:
		case 0x45:
		case 0x4a:
			return 60.0;
			break;

		// Fallback for unknown codes
		default:
			return 60.0;
	}
}

void InitTimer(void) {
	int temp;
	VILimit = GetVILimit();
	if (Timers.useFpsModifier) {
		temp = Timers.fpsModifier ; 
	}  
	else {
		temp = 100;
	}
	VILimitMicroseconds = (double) 1000000.0/(VILimit * temp / 100);
	Timers.frameDrawn = 0;
}

extern int stop;
extern unsigned int usleep(unsigned int us);
void check_menu_buttons(void); // gc_input/input.c

// Microseconds from the 64-bit time base. The 32-bit gettick() counter wraps
// in about a minute, and its microsecond value wraps at a value that is not
// 2^32, so differences across the wrap were wrong.
static inline u64 now_us(void) {
	return ticks_to_microsecs(gettime());
}

#ifdef DOLPHIN_LOG
// Benchmark for the Dolphin harness: the Wii time taken to reach every 300th
//   VI since the game started, and the frames drawn by then
static unsigned int bench_vis, bench_frames;
// VIs since the game started (gc_input's scripted input goes by it)
unsigned int dlog_vi_count(void) { return bench_vis; }
static void bench_tick(void) {
	static u64 start;
	u64 now = now_us();
	if (!start) start = now;
	if (bench_vis % 300 == 0)
		dlog("BENCH vi=%u ms=%u frames=%u", bench_vis,
		     (unsigned int)((now - start) / 1000), bench_frames);
}
#endif

void new_frame(void) {
	u64 CurrentFPSTime;
	static u64 CounterTime;
	static int Fps_Counter=0;
	
	if (stop) {
		CounterTime = now_us();
		Fps_Counter = 0;
		return;
	}
	
	//if (!Config.showFPS) return;
#ifdef DOLPHIN_LOG
	bench_frames++;
#endif
	Fps_Counter++;
	Timers.frameDrawn = 1;
	
	CurrentFPSTime = now_us();
	
	if (CounterTime > CurrentFPSTime) {
		CounterTime = CurrentFPSTime;
		Fps_Counter = 0;
	}
	else if (CurrentFPSTime - CounterTime >= 500000) {
		Timers.fps = (float) (Fps_Counter * 1000000.0 / (double)(CurrentFPSTime - CounterTime));
		CounterTime = CurrentFPSTime;
		Fps_Counter = 0;
	}
}

void new_vi(void) {
	u64 Dif;
	u64 CurrentFPSTime;
	static u64 LastFPSTime = 0;
	static u64 CounterTime = 0;
	u64 CalculatedTime;
	static int VI_Counter = 0;
	static int VI_WaitCounter = 0;
	s64 time;

	if (stop) {
		CounterTime = now_us();
		VI_Counter = 0;
		return;
	}

	// The menu buttons also work while the game isn't reading its pads
	check_menu_buttons();
	if (stop) return;

	start_section(IDLE_SECTION);
//	if ( (!Config.showVIS) && (!Config.limitFps) ) return;
	VI_Counter++;
#ifdef DOLPHIN_LOG
	bench_vis++;
	bench_tick();
#endif

	CurrentFPSTime = now_us();

	Dif = CurrentFPSTime - LastFPSTime;
	if (Timers.limitVIs) {
		if (Timers.limitVIs == 2 && Timers.frameDrawn == 0)
			VI_WaitCounter++;
		else
		{
			if (Dif <  (double) VILimitMicroseconds * (VI_WaitCounter + 1) )
			{
				CalculatedTime = CounterTime + (u64)((double)VILimitMicroseconds * (double)VI_Counter);
				time = (s64)(CalculatedTime - CurrentFPSTime);
				if (time>0&&time<1000000) {
					usleep((unsigned int)time);
					// Only account for time actually slept
					CurrentFPSTime = CurrentFPSTime + time;
				}
			}
			Timers.frameDrawn = 0;
			VI_WaitCounter = 0;
		}
	}

	if (CounterTime > CurrentFPSTime) {
		CounterTime = now_us();
		VI_Counter = 0 ;
	}
	else if (CurrentFPSTime - CounterTime >= 500000) {
		Timers.vis = (float) (VI_Counter * 1000000.0 / (double)(CurrentFPSTime - CounterTime));
		CounterTime = now_us();
		VI_Counter = 0 ;
	}

	LastFPSTime = CurrentFPSTime ;
    end_section(IDLE_SECTION);
}
