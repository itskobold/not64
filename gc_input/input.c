/**
 * Wii64 - input.c
 * Copyright (C) 2007, 2008, 2009, 2010 Mike Slegeir
 * Copyright (C) 2007, 2008, 2009, 2010 sepp256
 * 
 * Input plugin for GC/Wii
 *
 * Wii64 homepage: http://www.emulatemii.com
 * email address: tehpola@gmail.com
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
#include <stdio.h>
#include <ogc/lwp_watchdog.h>

#include "../main/winlnxdefs.h"
#include "InputPlugin.h"
#include "Controller_#1.1.h"
#include "PakIO.h"
#include "controller.h"
#include "wfctl.h"
#include "../main/wii64config.h"
#ifdef DOLPHIN_LOG
#include "../main/dolphin_log.h"
#endif

#ifdef USE_GUI

#endif

static CONTROL_INFO control_info;
static BOOL lastData[4];

virtualControllers_t virtualControllers[4];

controller_t* controller_ts[num_controller_t] =
#if defined(WII) && !defined(NO_BT)
	{ &controller_GC,
	  &controller_Classic,
	  &controller_WiimoteNunchuk,
	  &controller_Wiimote,
	 };
#else
	{ &controller_GC,
	 };
#endif

// Use to invoke func on the mapped controller with args
#define DO_CONTROL(Control,func,args...) \
	virtualControllers[Control].control->func( \
		virtualControllers[Control].number, ## args)

unsigned char mempack_crc(unsigned char *data);

static BYTE writePak(int Control, BYTE* Command){
	// From N-Rage Plugin by Norbert Wladyka
	BYTE* data = &Command[2];
	unsigned int dwAddress = (Command[0] << 8) + (Command[1] & 0xE0);

	if( dwAddress == PAK_IO_RUMBLE ){
		rumble_player(Control, *data);
	} else if( dwAddress >= 0x8000 && dwAddress < 0x9000 ){
		lastData[Control] = (*data) ? TRUE : FALSE;
	}

	data[32] = mempack_crc(data);
	return RD_OK;
}

static BYTE readPak(int Control, BYTE* Command){
	// From N-Rage Plugin by Norbert Wladyka
	BYTE* data = &Command[2];
	unsigned int dwAddress = (Command[0] << 8) + (Command[1] & 0xE0);

	int i;
	if( ((dwAddress >= 0x8000) && (dwAddress < 0x9000)) && lastData[Control] )
		for(i=0; i<32; ++i) data[i] = 0x80;
	else
		for(i=0; i<32; ++i) data[i] = 0;

	data[32] = mempack_crc(data);
	return RD_OK;
}

/******************************************************************
  Function: CloseDLL
  Purpose:  This function is called when the emulator is closing
            down allowing the dll to de-initialise.
  input:    none
  output:   none
*******************************************************************/
EXPORT void CALL CloseDLL (void)
{
}

/******************************************************************
  Function: ControllerCommand
  Purpose:  To process the raw data that has just been sent to a
            specific controller.
  input:    - Controller Number (0 to 3) and -1 signalling end of
              processing the pif ram.
			- Pointer of data to be processed.
  output:   none

  note:     This function is only needed if the DLL is allowing raw
            data, or the plugin is set to raw

            the data that is being processed looks like this:
            initilize controller: 01 03 00 FF FF FF
            read controller:      01 04 01 FF FF FF FF
*******************************************************************/
EXPORT void CALL ControllerCommand ( int Control, BYTE * Command)
{
	// We don't need to handle this because apparently
	//   a call to ReadController immediately follows
	return;
}

/******************************************************************
  Function: DllAbout
  Purpose:  This function is optional function that is provided
            to give further information about the DLL.
  input:    a handle to the window that calls this function
  output:   none
*******************************************************************/
EXPORT void CALL DllAbout ( HWND hParent )
{
#ifdef USE_GUI

#else
	char s[] = "Input plugin for Mupen64 emulator for GC\n\tby Mike Slegeir\n";
   	printf(s);
#endif
}

/******************************************************************
  Function: DllConfig
  Purpose:  This function is optional function that is provided
            to allow the user to configure the dll
  input:    a handle to the window that calls this function
  output:   none
*******************************************************************/
EXPORT void CALL DllConfig ( HWND hParent )
{
}

/******************************************************************
  Function: DllTest
  Purpose:  This function is optional function that is provided
            to allow the user to test the dll
  input:    a handle to the window that calls this function
  output:   none
*******************************************************************/
EXPORT void CALL DllTest ( HWND hParent )
{
}

/******************************************************************
  Function: GetDllInfo
  Purpose:  This function allows the emulator to gather information
            about the dll by filling in the PluginInfo structure.
  input:    a pointer to a PLUGIN_INFO stucture that needs to be
            filled by the function. (see def above)
  output:   none
*******************************************************************/
EXPORT void CALL GetDllInfo ( PLUGIN_INFO * PluginInfo )
{
   PluginInfo->Version = 0x0101;
   PluginInfo->Type = PLUGIN_TYPE_CONTROLLER;
   strcpy(PluginInfo->Name, "Gamecube input plugin");
}

/******************************************************************
  Function: GetKeys
  Purpose:  To get the current state of the controllers buttons.
  input:    - Controller Number (0 to 3)
            - A pointer to a BUTTONS structure to be filled with
			the controller state.
  output:   none
*******************************************************************/
extern int stop;
static u64 lastReassign;

// Automatic assignment follows controllers that connect, leave or change
// slot during the game too (about twice a second; the menu does it every
// frame)
static void reassign_in_game(void){
	if(padAutoAssign != PADAUTOASSIGN_AUTOMATIC) return;
	u64 now = gettime();
	if(lastReassign && ticks_to_millisecs(diff_ticks(lastReassign, now)) < 500)
		return;
	lastReassign = now ? now : 1;
	auto_assign_controllers();
}

#ifdef DOLPHIN_LOG
#include <stdlib.h>
/* Scripted input for the Dolphin harness: sd:/not64/input.txt, one line per
 * press, "FROM TO BUTTON..." with FROM and TO in VIs since the game started
 * and BUTTON one of A B Z START L R UP DOWN LEFT RIGHT CU CD CL CR, or X=n
 * or Y=n for the stick. When the file exists, it is player 1's only input */
#define SCRIPT_MAX 64
static struct { unsigned int from, to; BUTTONS keys; } script[SCRIPT_MAX];
static int script_len = -1;

static void script_load(void)
{
	char line[160];
	FILE *f = fopen("sd:/not64/input.txt", "r");
	script_len = 0;
	if (!f) return;
	while (script_len < SCRIPT_MAX && fgets(line, sizeof(line), f)) {
		char *tok, *save;
		unsigned int from, to;
		BUTTONS k;
		if (sscanf(line, "%u %u", &from, &to) != 2) continue;
		k.Value = 0;
		strtok_r(line, " \t\r\n", &save);
		strtok_r(NULL, " \t\r\n", &save);
		while ((tok = strtok_r(NULL, " \t\r\n", &save))) {
			if (!strcmp(tok, "A")) k.A_BUTTON = 1;
			else if (!strcmp(tok, "B")) k.B_BUTTON = 1;
			else if (!strcmp(tok, "Z")) k.Z_TRIG = 1;
			else if (!strcmp(tok, "START")) k.START_BUTTON = 1;
			else if (!strcmp(tok, "L")) k.L_TRIG = 1;
			else if (!strcmp(tok, "R")) k.R_TRIG = 1;
			else if (!strcmp(tok, "UP")) k.U_DPAD = 1;
			else if (!strcmp(tok, "DOWN")) k.D_DPAD = 1;
			else if (!strcmp(tok, "LEFT")) k.L_DPAD = 1;
			else if (!strcmp(tok, "RIGHT")) k.R_DPAD = 1;
			else if (!strcmp(tok, "CU")) k.U_CBUTTON = 1;
			else if (!strcmp(tok, "CD")) k.D_CBUTTON = 1;
			else if (!strcmp(tok, "CL")) k.L_CBUTTON = 1;
			else if (!strcmp(tok, "CR")) k.R_CBUTTON = 1;
			else if (!strncmp(tok, "X=", 2)) k.X_AXIS = atoi(tok + 2);
			else if (!strncmp(tok, "Y=", 2)) k.Y_AXIS = atoi(tok + 2);
		}
		script[script_len].from = from;
		script[script_len].to = to;
		script[script_len].keys = k;
		script_len++;
	}
	fclose(f);
	dlog("input script: %d presses", script_len);
}

static int script_keys(int Control, BUTTONS *Keys)
{
	unsigned int vi;
	int i;
	if (script_len < 0) script_load();
	if (script_len == 0) return 0;
	Keys->Value = 0;
	if (Control != 0) return 1;
	vi = dlog_vi_count();
	for (i = 0; i < script_len; i++)
		if (vi >= script[i].from && vi < script[i].to) {
			static int last = -1;
			Keys->Value |= script[i].keys.Value;
			if (last != i) { dlog("input script: VI %u press %d", vi, i); last = i; }
		}
	return 1;
}
#endif

EXPORT void CALL GetKeys(int Control, BUTTONS * Keys )
{
#ifdef DOLPHIN_LOG
	if (script_keys(Control, Keys)) return;
#endif
	reassign_in_game();
	if(!player_usable(Control)){
		memset(Keys, 0, sizeof(BUTTONS));
		return;
	}
	if(read_player(Control, Keys))
		stop = 1;
#if defined(WII) && !defined(NO_BT)
	// Need to switch between Classic and WiimoteNunchuck if user swapped extensions
	if(virtualControllers[Control].inUse && virtualControllers[Control].control &&
	   !virtualControllers[Control].control->available[virtualControllers[Control].number]){
		switch(padType[Control]){
		case PADTYPE_WII:
			if(controller_Classic.available[virtualControllers[Control].number])
				assign_controller(Control, &controller_Classic, virtualControllers[Control].number);
			else if(controller_WiimoteNunchuk.available[virtualControllers[Control].number])
				assign_controller(Control, &controller_WiimoteNunchuk, virtualControllers[Control].number);
			else if(controller_Wiimote.available[virtualControllers[Control].number])
				assign_controller(Control, &controller_Wiimote, virtualControllers[Control].number);
			break;
		}
	}
#endif
}

/******************************************************************
  Function: InitiateControllers
  Purpose:  This function initialises how each of the controllers
            should be handled.
  input:    - The handle to the main window.
            - A controller structure that needs to be filled for
			  the emulator to know how to handle each controller.
  output:   none
*******************************************************************/
EXPORT void CALL InitiateControllers (CONTROL_INFO ControlInfo)
{
	control_info = ControlInfo;

	init_controller_ts();

	auto_assign_controllers();
}

/******************************************************************
  Function: ReadController
  Purpose:  To process the raw data in the pif ram that is about to
            be read.
  input:    - Controller Number (0 to 3) and -1 signalling end of
              processing the pif ram.
			- Pointer of data to be processed.
  output:   none
  note:     This function is only needed if the DLL is allowing raw
            data.
*******************************************************************/
EXPORT void CALL ReadController ( int Control, BYTE * Command )
{
	if(Control < 0 || !Command) return;

	// From N-Rage Plugin by Norbert Wladyka
	switch(Command[2]){
	case RD_RESETCONTROLLER:
	case RD_GETSTATUS:
		// expected: controller gets 1 byte (command), controller sends back 3 bytes
		// should be:	Command[0] == 0x01
		//				Command[1] == 0x03
		Command[3] = RD_GAMEPAD | RD_ABSOLUTE;
		Command[4] = RD_NOEEPROM;
		if(control_info.Controls[Control].Present)
			Command[5] = ( control_info.Controls[Control].Plugin != PLUGIN_NONE )
			              ? RD_PLUGIN : RD_NOPLUGIN;
		else
			Command[5] = RD_NOPLUGIN | RD_NOTINITIALIZED;
		break;
	case RD_READKEYS:
		// I don't think I should be getting this command
		//   but just in case
		GetKeys(Control, (BUTTONS*)&Command[3]);
		break;
	case RD_READPAK:
		readPak(Control, &Command[3]);
		break;
	case RD_WRITEPAK:
		writePak(Control, &Command[3]);
		break;
	case RD_READEEPROM:
		// Should be handled by the Emulator
		break;
	case RD_WRITEEPROM:
		// Should be handled by the Emulator
		break;
	default:
		// only accessible if the Emulator has bugs.. or maybe the Rom is flawed
		Command[1] = Command[1] | RD_ERROR;
	}
}

/******************************************************************
  Function: RomClosed
  Purpose:  This function is called when a rom is closed.
  input:    none
  output:   none
*******************************************************************/
EXPORT void CALL RomClosed (void)
{

}

/******************************************************************
  Function: RomOpen
  Purpose:  This function is called when a rom is open. (from the
            emulation thread)
  input:    none
  output:   none
*******************************************************************/
EXPORT void CALL RomOpen (void)
{
}

/******************************************************************
  Function: WM_KeyDown
  Purpose:  To pass the WM_KeyDown message from the emulator to the
            plugin.
  input:    wParam and lParam of the WM_KEYDOWN message.
  output:   none
*******************************************************************/
EXPORT void CALL WM_KeyDown( WPARAM wParam, LPARAM lParam )
{
}
/******************************************************************
  Function: WM_KeyUp
  Purpose:  To pass the WM_KEYUP message from the emulator to the
            plugin.
  input:    wParam and lParam of the WM_KEYDOWN message.
  output:   none
*******************************************************************/
EXPORT void CALL WM_KeyUp( WPARAM wParam, LPARAM lParam )
{
}
static int gc_companion(int Control);

void pauseInput(void){
	int i;
	for(i=0; i<4; ++i){
		if(virtualControllers[i].inUse){
			DO_CONTROL(i, assign, virtualControllers[i].number);
			DO_CONTROL(i, pause);
		}
		// stop the companion GameCube pad's rumble too
		if(gc_companion(i) >= 0)
			controller_GC.pause(gc_companion(i));
	}
}

void resumeInput(void){
	int i;
	for(i=0; i<4; ++i){
		if(virtualControllers[i].inUse){
			DO_CONTROL(i, assign, i);
			DO_CONTROL(i, resume);
		}
	}
}

void init_controller_ts(void){
	int i, j;
	for(i=0; i<num_controller_t; ++i){
		controller_ts[i]->refreshAvailable();

		for(j=0; j<4; ++j){
			memcpy(&controller_ts[i]->config[j],
			       &controller_ts[i]->config_default,
			       sizeof(controller_config_t));
			memcpy(&controller_ts[i]->config_slot[j],
			       &controller_ts[i]->config_default,
			       sizeof(controller_config_t));
		}
	}
}

void assign_controller(int wv, controller_t* type, int wp){
	virtualControllers[wv].control = type;
	virtualControllers[wv].inUse   = 1;
	virtualControllers[wv].number  = wp;
	virtualControllers[wv].config  = &type->config[wv];

	control_info.Controls[wv].Present = 1;
	if (pakMode[wv] == PAKMODE_MEMPAK)	control_info.Controls[wv].Plugin  = PLUGIN_MEMPAK;
	else								control_info.Controls[wv].Plugin  = PLUGIN_RAW;
}

void unassign_controller(int wv){
	virtualControllers[wv].control = NULL;
	virtualControllers[wv].inUse   = 0;
	virtualControllers[wv].number  = -1;

	control_info.Controls[wv].Present = 0;
	control_info.Controls[wv].Plugin  = PLUGIN_NONE;
}

// Automatic assignment goes by slot: player N is whatever Bluetooth
// controller holds slot N (a Wii Remote with its extension, a Wii U Pro
// Controller, or a DS4 that fakemote shows as a Wii Remote), and the
// GameCube pad in port N plays alongside it (read_player). A GameCube pad
// alone in port N is player N. GameCube pads never push a Bluetooth
// controller into another slot.
void auto_assign_controllers(void){
	int i,t;

	for(t=0; t<num_controller_t; ++t)
		controller_ts[t]->refreshAvailable();

	for(i=0; i<4; ++i){
		controller_t* type = NULL;
		for(t=0; t<num_controller_t && !type; ++t)
			if(controller_ts[t] != &controller_GC && controller_ts[t]->available[i])
				type = controller_ts[t];
		if(!type && controller_GC.available[i])
			type = &controller_GC;

		if(type){
			// also applies a changed Controller Pak / Rumble Pak choice
			assign_controller(i, type, i);
			padType[i] = type == &controller_GC ? PADTYPE_GAMECUBE : PADTYPE_WII;
			padAssign[i] = i;
		} else if(i == 0){
			// Player 1 is always plugged in, so a controller connected
			// later is picked up and games don't report it missing
#if defined(WII) && !defined(NO_BT)
			type = &controller_Wiimote;
			padType[i] = PADTYPE_WII;
#else
			type = &controller_GC;
			padType[i] = PADTYPE_GAMECUBE;
#endif
			assign_controller(i, type, i);
			padAssign[i] = i;
		} else {
			unassign_controller(i);
			padType[i] = PADTYPE_NONE;
			padAssign[i] = i;
		}
	}
}

// The GameCube pad playing alongside player Control's Bluetooth controller
// (automatic assignment only), or -1
static int gc_companion(int Control){
#if defined(WII) && !defined(NO_BT)
	if(padAutoAssign != PADAUTOASSIGN_AUTOMATIC) return -1;
	if(!virtualControllers[Control].inUse || virtualControllers[Control].control == &controller_GC)
		return -1;
	return controller_GC.available[Control] ? Control : -1;
#else
	return -1;
#endif
}

int player_usable(int Control){
	return (virtualControllers[Control].inUse &&
	        virtualControllers[Control].control != NULL &&
	        virtualControllers[Control].number >= 0 &&
	        virtualControllers[Control].number < 4) ||
	       gc_companion(Control) >= 0;
}

// Either stick, whichever is pushed further from the centre
static void pick_stick(BUTTONS* keys, const BUTTONS* other){
	int x = keys->X_AXIS, y = keys->Y_AXIS;
	int ox = other->X_AXIS, oy = other->Y_AXIS;
	if(ox*ox + oy*oy > x*x + y*y){
		keys->X_AXIS = other->X_AXIS;
		keys->Y_AXIS = other->Y_AXIS;
	}
}

#if defined(WII) && !defined(NO_BT)
unsigned int wfctl_mask_Classic_R_OR_ZR(void);

// WiiFlow's mappings for this game (wfctl.h): for each controller it gave a scheme for, what each
// N64 button is on. read_player reads such a controller through a copy of its mapping with these
// buttons in; the mappings themselves, which are saved, stay as they are.
static const char *const game_inputs[] = {
	"a", "b", "z", "l", "r", "start", "c_up", "c_down", "c_left", "c_right",
	"up", "down", "left", "right" };
#define GAME_INPUTS (sizeof(game_inputs) / sizeof(game_inputs[0]))
enum { GAME_CLASSIC, GAME_NUNCHUK, GAME_GC, GAME_TYPES };
static struct {
	int set;
	button_t btn[GAME_INPUTS];
} game_ctl[GAME_TYPES];

static unsigned int game_mask(int type, int b){
	if(b == WFB_NONE) return 0;
	return type == GAME_CLASSIC ? wfctl_mask_Classic(b)
	     : type == GAME_NUNCHUK ? wfctl_mask_WiimoteNunchuk(b)
	                            : wfctl_mask_GC(b);
}

static void game_controls_add(void* ctx, int scheme, const char* input, const wfctl_buttons* btns){
	int type = scheme == WFCTL_CLASSIC ? GAME_CLASSIC : scheme == WFCTL_NUNCHUK ? GAME_NUNCHUK
	         : scheme == WFCTL_GAMECUBE ? GAME_GC : -1;
	int i, k;
	unsigned int m;
	if(type < 0) return;
	if(!game_ctl[type].set){
		// a scheme is complete: what it leaves out has no button (a mask never all held)
		game_ctl[type].set = 1;
		for(k=0; k<(int)GAME_INPUTS; ++k){
			game_ctl[type].btn[k].index = 0;
			game_ctl[type].btn[k].mask = ~0;
			game_ctl[type].btn[k].name = "WiiFlow";
		}
	}
	i = wfctl_lookup(input, strlen(input), game_inputs, GAME_INPUTS);
	if(i < 0) return;
	if(btns->both && btns->b[1] != WFB_NONE){
		unsigned int a = game_mask(type, btns->b[0]), b = game_mask(type, btns->b[1]);
		m = (a && b) ? a | b : 0;
	} else if(type == GAME_CLASSIC && btns->b[1] != WFB_NONE &&
	          ((btns->b[0] == WFB_C_R && btns->b[1] == WFB_C_ZR) || (btns->b[0] == WFB_C_ZR && btns->b[1] == WFB_C_R)))
		m = wfctl_mask_Classic_R_OR_ZR();
	else // one button, or either of two: the first (a mask here is all held, never either)
		m = game_mask(type, btns->b[0]);
	game_ctl[type].btn[i].mask = m ? m : ~0;
}

void load_game_controls(int argc, char *argv[]){
	wfctl_read(argc, argv, game_controls_add, NULL);
}

// The mapping to read a controller of this type with: base, or a copy (in tmp) with WiiFlow's
// buttons in
static controller_config_t* game_config(controller_t* type, controller_config_t* base, controller_config_t* tmp){
	int t = type == &controller_Classic ? GAME_CLASSIC : type == &controller_WiimoteNunchuk ? GAME_NUNCHUK
	      : type == &controller_GC ? GAME_GC : -1;
	button_t* b;
	if(t < 0 || !game_ctl[t].set || !base) return base;
	b = game_ctl[t].btn;
	*tmp = *base;
	tmp->A = &b[0];   tmp->B = &b[1];   tmp->Z = &b[2];   tmp->L = &b[3];   tmp->R = &b[4];
	tmp->START = &b[5];
	tmp->CU = &b[6];  tmp->CD = &b[7];  tmp->CL = &b[8];  tmp->CR = &b[9];
	tmp->DU = &b[10]; tmp->DD = &b[11]; tmp->DL = &b[12]; tmp->DR = &b[13];
	return tmp;
}
#else
void load_game_controls(int argc, char *argv[]){ }
static controller_config_t* game_config(controller_t* type, controller_config_t* base, controller_config_t* tmp){
	return base;
}
#endif

// Player Control's input: its controller's, and its companion GameCube
// pad's on top. Returns nonzero when either asks to leave the game.
int read_player(int Control, BUTTONS* keys){
	int stop_requested = 0;
	int gc = gc_companion(Control);

	controller_config_t game;
	memset(keys, 0, sizeof(BUTTONS));
	if(virtualControllers[Control].inUse && virtualControllers[Control].control)
		stop_requested |= virtualControllers[Control].control->GetKeys(
			virtualControllers[Control].number, keys,
			game_config(virtualControllers[Control].control, virtualControllers[Control].config, &game));

	if(gc >= 0){
		BUTTONS pad;
		stop_requested |= controller_GC.GetKeys(gc, &pad, game_config(&controller_GC, &controller_GC.config[Control], &game));
		BUTTONS sticks = *keys;
		pick_stick(&sticks, &pad);
		keys->Value |= pad.Value;      // pressed is 1
		keys->X_AXIS = sticks.X_AXIS;  // the OR above mixed the sticks
		keys->Y_AXIS = sticks.Y_AXIS;
	}
	return stop_requested;
}

void rumble_player(int Control, int rumble){
	int gc = gc_companion(Control);
	if(virtualControllers[Control].inUse && virtualControllers[Control].control)
		virtualControllers[Control].control->rumble(virtualControllers[Control].number, rumble);
	if(gc >= 0)
		controller_GC.rumble(gc, rumble);
}

// The menu buttons (each controller's menu combo, Home on a Bluetooth
// controller, Start+Z held on a GameCube pad) are checked every frame as well
// as when the game reads its pads, so they work while a game isn't reading
// them (loading screens, cutscenes). Only called while the game runs.
void check_menu_buttons(void){
	int i;
	if(stop) return;
	for(i=0; i<4; ++i){
		BUTTONS keys;
		if(player_usable(i) && read_player(i, &keys)){
			stop = 1;
#ifdef DOLPHIN_LOG
			dlog("menu buttons pressed on controller %d: stopping", i);
#endif
		}
	}
}

// Reads the four mappings save_mappings() wrote into out; 0 (out untouched) if the
// file is short, for another controller or another version
static int read_mappings(FILE* f, controller_t* controller, controller_config_t* out){
	int i;
	char magic[4] = { 
		'W', 64, controller->identifier, CONTROLLER_CONFIG_VERSION
	};
	char actual[4];
	if(fread(actual, 1, 4, f) != 4 || memcmp(magic, actual, 4))
		return 0;

	// The file is untrusted: check every read and index. A mapping that is
	// out of range falls back to the default; a short file loads nothing.
	controller_config_t slots[4];
	const controller_config_t* def = &controller->config_default;
	int ok = 1;

	inline int readInt(int* value){
		if(fread(value, 4, 1, f) != 1){
			ok = 0;
			return 0;
		}
		return 1;
	}
	inline button_t* getPointer(button_t* list, int size, button_t* fallback){
		int index;
		if(!readInt(&index) || index < 0 || index >= size)
			return fallback;
		return list + index;
	}
	inline button_t* getButton(button_t* fallback){
		return getPointer(controller->buttons, controller->num_buttons, fallback);
	}
	
	for(i=0; i<4; ++i){
		slots[i] = *def;
		slots[i].DL = getButton(def->DL);
		slots[i].DR = getButton(def->DR);
		slots[i].DU = getButton(def->DU);
		slots[i].DD = getButton(def->DD);
		
		slots[i].A     = getButton(def->A);
		slots[i].B     = getButton(def->B);
		slots[i].START = getButton(def->START);
		
		slots[i].L = getButton(def->L);
		slots[i].R = getButton(def->R);
		slots[i].Z = getButton(def->Z);
		
		slots[i].CL = getButton(def->CL);
		slots[i].CR = getButton(def->CR);
		slots[i].CU = getButton(def->CU);
		slots[i].CD = getButton(def->CD);
		
		slots[i].analog = 
			getPointer(controller->analog_sources, controller->num_analog_sources, def->analog);
		slots[i].exit =
			getPointer(controller->menu_combos, controller->num_menu_combos, def->exit);
		int inverted;
		if(readInt(&inverted))
			slots[i].inverted = inverted & 3;
	}

	if(!ok)
		return 0;
	memcpy(out, slots, sizeof(slots));
	return 1;
}

int load_configurations(FILE* f, controller_t* controller){
	int j;
	if(!read_mappings(f, controller, controller->config_slot))
		return 0;

	if (loadButtonSlot != LOADBUTTON_DEFAULT)
		for(j=0; j<4; ++j)
			memcpy(&controller->config[j],
			       &controller->config_slot[(int)loadButtonSlot],
			       sizeof(controller_config_t));
	
	return 1;
}

static void save_mappings(FILE* f, controller_t* controller, controller_config_t* slots){
	int i;
	char magic[4] = { 
		'W', 64, controller->identifier, CONTROLLER_CONFIG_VERSION
	};
	fwrite(magic, 1, 4, f);
	
	for(i=0; i<4; ++i){
		fwrite(&slots[i].DL->index, 4, 1, f);
		fwrite(&slots[i].DR->index, 4, 1, f);
		fwrite(&slots[i].DU->index, 4, 1, f);
		fwrite(&slots[i].DD->index, 4, 1, f);
		
		fwrite(&slots[i].A->index, 4, 1, f);
		fwrite(&slots[i].B->index, 4, 1, f);
		fwrite(&slots[i].START->index, 4, 1, f);
		
		fwrite(&slots[i].L->index, 4, 1, f);
		fwrite(&slots[i].R->index, 4, 1, f);
		fwrite(&slots[i].Z->index, 4, 1, f);
		
		fwrite(&slots[i].CL->index, 4, 1, f);
		fwrite(&slots[i].CR->index, 4, 1, f);
		fwrite(&slots[i].CU->index, 4, 1, f);
		fwrite(&slots[i].CD->index, 4, 1, f);
		
		fwrite(&slots[i].analog->index, 4, 1, f);
		fwrite(&slots[i].exit->index, 4, 1, f);
		fwrite(&slots[i].inverted, 4, 1, f);
	}
}

void save_configurations(FILE* f, controller_t* controller){
	save_mappings(f, controller, controller->config_slot);
}

// The mappings in use, kept between starts (Load Button Slot "Last used"): every
// controller type's four, one after another, in controller_ts order
static const char* controls_in_use_path = "sd:/not64/controls.cfg";

void load_controls_in_use(const char* path){
	int i;
	controls_in_use_path = path;
	FILE* f = fopen(path, "rb");
	if(!f) return;
	for(i=0; i<num_controller_t; ++i){
		controller_config_t in_use[4];
		if(!read_mappings(f, controller_ts[i], in_use))
			break; // the rest keep their defaults
		memcpy(controller_ts[i]->config, in_use, sizeof(in_use));
	}
	fclose(f);
}

void save_controls_in_use(void){
	int i;
	FILE* f = fopen(controls_in_use_path, "wb");
	if(!f) return;
	for(i=0; i<num_controller_t; ++i)
		save_mappings(f, controller_ts[i], controller_ts[i]->config);
	fclose(f);
}
