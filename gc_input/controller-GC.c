/**
 * Wii64 - controller-GC.c
 * Copyright (C) 2007, 2008, 2009 Mike Slegeir
 * Copyright (C) 2007, 2008, 2009 sepp256
 * 
 * Gamecube controller input module
 *
 * Wii64 homepage: http://www.emulatemii.com
 * email address: tehpola@gmail.com
 *                sepp256@gmail.com
 *
 *
 * This program is free software; you can redistribute it and/
 * or modify it under the terms of the GNU General Public Li-
 * cence as published by the Free Software Foundation; either
 * version 2 of the Licence, or any later version.
 *
 * This program is distributed in the hope that it will be use-
 * ful, but WITHOUT ANY WARRANTY; without even the implied war-
 * ranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public Licence for more details.
 *
**/


#include <string.h>
#include <ogc/si.h>
#include <ogc/pad.h>
#include <ogc/lwp_watchdog.h>
#include "controller.h"
#include "wfctl.h"

enum {
	STICK_AS_ANALOG = 1, SUBSTICK_AS_ANALOG = 2, BUTTON_AS_ANALOG = 3,
};

/* devkitPro libogc's PAD_ButtonsHeld gives the digital buttons only. The sticks and the analog
   triggers count as buttons too (past the thresholds libogc-rice used), in the upper 16 bits. */
#define GC_BUTTON_Z         PAD_TRIGGER_Z
#define GC_BUTTON_L         PAD_TRIGGER_L
#define GC_BUTTON_R         PAD_TRIGGER_R
#define GC_STICK_LEFT       (0x0001<<16)
#define GC_STICK_RIGHT      (0x0002<<16)
#define GC_STICK_DOWN       (0x0004<<16)
#define GC_STICK_UP         (0x0008<<16)
#define GC_SUBSTICK_LEFT    (0x0010<<16)
#define GC_SUBSTICK_RIGHT   (0x0020<<16)
#define GC_SUBSTICK_DOWN    (0x0040<<16)
#define GC_SUBSTICK_UP      (0x0080<<16)
#define GC_TRIGGER_L        (0x0100<<16)
#define GC_TRIGGER_R        (0x0200<<16)
#define GC_ANALOG_A         (0x0400<<16)	// libogc-rice's analog A/B: devkitPro libogc's pad
#define GC_ANALOG_B         (0x0800<<16)	// mode doesn't report them, so these are never held

static button_t buttons[] = {
	{  0, ~0,                 "None" },
	{  1, PAD_BUTTON_UP,      "D-Up" },
	{  2, PAD_BUTTON_LEFT,    "D-Left" },
	{  3, PAD_BUTTON_RIGHT,   "D-Right" },
	{  4, PAD_BUTTON_DOWN,    "D-Down" },
	{  5, GC_BUTTON_Z,        "Z" },
	{  6, GC_BUTTON_L,        "L" },
	{  7, GC_BUTTON_R,        "R" },
	{  8, PAD_BUTTON_A,       "A" },
	{  9, PAD_BUTTON_B,       "B" },
	{ 10, PAD_BUTTON_X,       "X" },
	{ 11, PAD_BUTTON_Y,       "Y" },
	{ 12, PAD_BUTTON_START,   "Start" },
	{ 13, GC_SUBSTICK_UP,     "C-Up" },
	{ 14, GC_SUBSTICK_LEFT,   "C-Left" },
	{ 15, GC_SUBSTICK_RIGHT,  "C-Right" },
	{ 16, GC_SUBSTICK_DOWN,   "C-Down" },
	{ 17, GC_STICK_UP,        "A-Up" },
	{ 18, GC_STICK_LEFT,      "A-Left" },
	{ 19, GC_STICK_RIGHT,     "A-Right" },
	{ 20, GC_STICK_DOWN,      "A-Down" },
	{ 21, GC_TRIGGER_L,       "L-Mid" },
	{ 22, GC_TRIGGER_R,       "R-Mid" },
	{ 23, GC_ANALOG_A,        "A-Mid" },
	{ 24, GC_ANALOG_B,        "B-Mid" },
};

static button_t analog_sources[] = {
	{ 0, STICK_AS_ANALOG,    "Analog Stick" },
	{ 1, SUBSTICK_AS_ANALOG, "C-Stick" },
	{ 2, BUTTON_AS_ANALOG,   "D-Pad" },
};

// The menu opens only by holding Start + Z: no other combo to pick
static button_t menu_combos[] = {
	{ 0, 0, "Hold Start+Z" },
};

static unsigned int getButtons(int Control){
	unsigned int b = PAD_ButtonsHeld(Control);
	s8 x = PAD_StickX(Control), y = PAD_StickY(Control);
	s8 cx = PAD_SubStickX(Control), cy = PAD_SubStickY(Control);
	if(x < -50)  b |= GC_STICK_LEFT;
	if(x > +50)  b |= GC_STICK_RIGHT;
	if(y < -50)  b |= GC_STICK_DOWN;
	if(y > +50)  b |= GC_STICK_UP;
	if(cx < -50) b |= GC_SUBSTICK_LEFT;
	if(cx > +50) b |= GC_SUBSTICK_RIGHT;
	if(cy < -50) b |= GC_SUBSTICK_DOWN;
	if(cy > +50) b |= GC_SUBSTICK_UP;
	if(PAD_TriggerL(Control) > 100) b |= GC_TRIGGER_L;
	if(PAD_TriggerR(Control) > 100) b |= GC_TRIGGER_R;
	return b;
}

// Hold Start + Z for MENU_HOLD_MS to open the menu (Wii Remotes, Classic
// Controllers and a DS4 use Home / PS). Start and Z are held back for a short
// window when pressed; pressed together within it, the game sees neither while
// they are held, so opening the menu never presses them in the game. Alone,
// each reaches the game once the window is over, or as a short tap if it was
// let go within it.
#define HOLDBACK_MS 100
#define TAP_MS      50 // a tap let go inside the window still reaches the game for this long

typedef struct {
	char held[2];
	u64  pressedAt[2];
	char tap[2];
	u64  tapAt[2];
	char together;
	char bothHeld;
	u64  bothSince;
	char menuFired;
} combo_t;

static combo_t combo[4];

static inline u32 msSince(u64 then, u64 now)
{
	return ticks_to_millisecs(diff_ticks(then, now));
}

// Returns Start / Z (PAD_BUTTON_START, PAD_TRIGGER_Z) as the game may see them,
// and sets *menu on the read the MENU_HOLD_MS hold completes
static unsigned int filterStartZ(int Control, unsigned int b, int* menu)
{
	static const unsigned int bit[2] = { PAD_BUTTON_START, PAD_TRIGGER_Z };
	combo_t* c = &combo[Control];
	u64 now = gettime();
	unsigned int out = 0;
	int k;

	for(k=0; k<2; ++k){
		int down = (b & bit[k]) != 0;
		if(down && !c->held[k]){
			c->held[k] = 1;
			c->pressedAt[k] = now;
			// the other one still inside its window: pressed together
			if(c->held[1-k] && msSince(c->pressedAt[1-k], now) < HOLDBACK_MS)
				c->together = 1;
		} else if(!down && c->held[k]){
			c->held[k] = 0;
			// let go within the window, alone: a tap
			if(!c->together && msSince(c->pressedAt[k], now) < HOLDBACK_MS){
				c->tap[k] = 1;
				c->tapAt[k] = now;
			}
		}
	}

	// the menu: both held for MENU_HOLD_MS, once per hold
	if(c->held[0] && c->held[1]){
		if(!c->bothHeld){
			c->bothHeld = 1;
			c->bothSince = now;
		} else if(!c->menuFired && msSince(c->bothSince, now) >= MENU_HOLD_MS){
			c->menuFired = 1;
			c->together = 1;
			*menu = 1;
		}
	} else {
		c->bothHeld = 0;
		c->menuFired = 0;
	}
	if(!c->held[0] && !c->held[1])
		c->together = 0;

	for(k=0; k<2; ++k){
		int on = 0;
		if(c->held[k]){
			c->tap[k] = 0;
			on = !c->together && msSince(c->pressedAt[k], now) >= HOLDBACK_MS;
		} else if(c->tap[k]){
			if(msSince(c->tapAt[k], now) < TAP_MS) on = 1;
			else c->tap[k] = 0;
		}
		if(on)
			out |= bit[k];
	}
	return out;
}

static int available(int Control) {
	u32 type;
	type = SI_Probe(Control);
	if(type == SI_GC_CONTROLLER || type == SI_GC_WAVEBIRD || type == SI_GC_STEERING){
		controller_GC.available[Control] = 1;
		return 1;
	} else {
		controller_GC.available[Control] = 0;
		return 0;
	}
}

static int _GetKeys(int Control, BUTTONS * Keys, controller_config_t* config)
{
	u32 connected = PAD_ScanPads();
	BUTTONS* c = Keys;
	memset(c, 0, sizeof(BUTTONS));

	if(!(connected & (PAD_CHAN0_BIT >> Control)))
		return 0;

	unsigned int b = getButtons(Control);
	// Start and Z (N64 Start and L) as the game sees them, held back
	int menu = 0;
	b = (b & ~(PAD_BUTTON_START|GC_BUTTON_Z)) | filterStartZ(Control, b, &menu);
	inline int isHeld(button_tp button){
		return (b & button->mask) == button->mask;
	}
	
	c->R_DPAD       = isHeld(config->DR);
	c->L_DPAD       = isHeld(config->DL);
	c->D_DPAD       = isHeld(config->DD);
	c->U_DPAD       = isHeld(config->DU);
	
	c->START_BUTTON = isHeld(config->START);
	c->B_BUTTON     = isHeld(config->B);
	c->A_BUTTON     = isHeld(config->A);

	c->Z_TRIG       = isHeld(config->Z);
	c->R_TRIG       = isHeld(config->R);
	c->L_TRIG       = isHeld(config->L);

	c->R_CBUTTON    = isHeld(config->CR);
	c->L_CBUTTON    = isHeld(config->CL);
	c->D_CBUTTON    = isHeld(config->CD);
	c->U_CBUTTON    = isHeld(config->CU);

	if(config->analog->mask == STICK_AS_ANALOG){
		c->X_AXIS = PAD_StickX(Control);
		c->Y_AXIS = PAD_StickY(Control);
	} else if(config->analog->mask == SUBSTICK_AS_ANALOG){
		c->X_AXIS = PAD_SubStickX(Control);
		c->Y_AXIS = PAD_SubStickY(Control);
	} else if(config->analog->mask == BUTTON_AS_ANALOG){
		if(b & PAD_BUTTON_RIGHT)
			c->X_AXIS = +80;
		else if(b & PAD_BUTTON_LEFT)
			c->X_AXIS = -80;
		if(b & PAD_BUTTON_UP)
			c->Y_AXIS = +80;
		else if(b & PAD_BUTTON_DOWN)
			c->Y_AXIS = -80;
	}
	if(config->inverted & 2) c->X_AXIS = -c->X_AXIS;
	if(config->inverted & 1) c->Y_AXIS = -c->Y_AXIS;

	// Return 1 when Start + Z has been held for MENU_HOLD_MS: the only way in
	return menu;
}

static void pause(int Control){
	PAD_ControlMotor(Control, PAD_MOTOR_STOP);
}

static void resume(int Control){
	// libogc-rice's PAD_SetAnalogMode(0) was here: devkitPro libogc keeps its own pad mode
}

static void rumble(int Control, int rumble){
	PAD_ControlMotor(Control, rumble ? PAD_MOTOR_RUMBLE : PAD_MOTOR_STOP);
}

static void configure(int Control, controller_config_t* config){
	// Don't know how this should be integrated
}

static void assign(int p, int v){
	// Nothing to do here
}

static void refreshAvailable(void);

controller_t controller_GC =
	{ 'G',
	  _GetKeys,
	  configure,
	  assign,
	  pause,
	  resume,
	  rumble,
	  refreshAvailable,
	  {0, 0, 0, 0},
	  sizeof(buttons)/sizeof(buttons[0]),
	  buttons,
	  sizeof(analog_sources)/sizeof(analog_sources[0]),
	  analog_sources,
	  sizeof(menu_combos)/sizeof(menu_combos[0]),
	  menu_combos,
	  { .DU       = &buttons[1],  // D-Pad Up
	    .DL       = &buttons[2],  // D-Pad Left
	    .DR       = &buttons[3],  // D-Pad Right
	    .DD       = &buttons[4],  // D-Pad Down
	    .Z        = &buttons[21], // Left Trigger
	    .L        = &buttons[5],  // Z
	    .R        = &buttons[22], // Right Trigger
	    .A        = &buttons[8],  // A
	    .B        = &buttons[9],  // B
	    .START    = &buttons[12], // Start
	    .CU       = &buttons[13], // C-Stick Up
	    .CL       = &buttons[14], // C-Stick Left
	    .CR       = &buttons[15], // C-Stick Right
	    .CD       = &buttons[16], // C-Stick Down
	    .analog   = &analog_sources[0],
	    .exit     = &menu_combos[0], // Hold Start+Z
	    .inverted = 0,
	  }
	 };

static void refreshAvailable(void){
	int i;
	for(i=0; i<4; ++i){
		available(i);
	}
}

// L and R as the defaults have them, pushed past the middle (a full press is past it too); Start
// and Z as the Start + Z filter lets them through
unsigned int wfctl_mask_GC(int b){
	static const unsigned int mask[] = { // G_A .. G_C_RIGHT
		PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_X, PAD_BUTTON_Y, GC_BUTTON_Z, GC_TRIGGER_L, GC_TRIGGER_R,
		PAD_BUTTON_START, PAD_BUTTON_UP, PAD_BUTTON_DOWN, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT,
		GC_SUBSTICK_UP, GC_SUBSTICK_DOWN, GC_SUBSTICK_LEFT, GC_SUBSTICK_RIGHT,
	};
	return (b >= WFB_G_A && b <= WFB_G_C_RIGHT) ? mask[b - WFB_G_A] : 0;
}
