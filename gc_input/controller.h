/**
 * Wii64 - controller.h
 * Copyright (C) 2007, 2008, 2009, 2010 Mike Slegeir
 * Copyright (C) 2007, 2008, 2009, 2010 sepp256
 * 
 * Standard prototypes for accessing different controllers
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


#ifndef CONTROLLER_H
#define CONTROLLER_H

#include <stdio.h>
#include "../main/winlnxdefs.h"
#ifndef PLUGIN_H
#include "Controller_#1.1.h"
#endif

void control_info_init(void);
void auto_assign_controllers(void);

typedef struct {
	int index;
	unsigned int mask;
	char* name;
} button_t;

typedef button_t* button_tp;

#define CONTROLLER_CONFIG_VERSION 1
typedef struct {
	button_tp DL, DR, DU, DD;
	button_tp A, B, START;
	button_tp L, R, Z;
	button_tp CL, CR, CU, CD;
	button_tp analog, exit;
	int inverted;
} controller_config_t;

typedef struct {
	// Identifier used in configuration file names
	char identifier;
	// Call GetKeys to read in BUTTONS for a controller of this type
	// You should pass in controller num for this type
	//   Not for the player number assigned
	//   (eg use GC Controller 1, not player 1)
	int (*GetKeys)(int, BUTTONS*, controller_config_t*);
	// Set the configuration for a controller of this type
	// You should pass in physical controller num as above
	void (*configure)(int, controller_config_t*);
	// Assign actual controller to virtual controller
	void (*assign)(int,int);
	// Pause/Resume a controller
	void (*pause)(int);
	void (*resume)(int);
	// Rumble controller (0 stops rumble)
	void (*rumble)(int, int);
	// Fill in available[] for this type
	void (*refreshAvailable)(void);
	// Controllers plugged in/available of this type
	char available[4];
	// Number of buttons available for this controller type
	int num_buttons;
	// Pointer to buttons for this controller type
	button_t* buttons;
	// Number of analog sources available for this controller type
	int num_analog_sources;
	// Pointer to analog sources for this controller type
	button_t* analog_sources;
	// Number of menu combos available for this controller type
	int num_menu_combos;
	// Pointer to analog sources for this controller type
	button_t* menu_combos;
	// Default controller mapping
	controller_config_t config_default; 
	// Current controller mapping
	controller_config_t config[4]; 
	// Saved controller mappings
	controller_config_t config_slot[4]; 
} controller_t;

typedef struct _virtualControllers_t {
	BOOL          inUse;   // This virtual controller is being controlled
	controller_t* control; // The type of controller being used
	int           number;  // The physical controller number
	controller_config_t* config; // This is no longer needed...
} virtualControllers_t;

extern virtualControllers_t virtualControllers[4];

// A player's controller and, with automatic assignment, the GameCube pad in
// the same port alongside it (input.c)
int player_usable(int Control);
int read_player(int Control, BUTTONS* keys);
void rumble_player(int Control, int rumble);
// Checks every player's menu buttons; called once per frame
void check_menu_buttons(void);
// How long Start+Z is held on a GameCube pad to open the menu
#define MENU_HOLD_MS 1000

// List of all the defined controller_t's
#if defined(WII) && !defined(NO_BT)

#define num_controller_t 4
extern controller_t controller_GC;
extern controller_t controller_Classic;
extern controller_t controller_WiimoteNunchuk;
extern controller_t controller_Wiimote;
extern controller_t* controller_ts[num_controller_t];

#else // WII && !NO_BT

#define num_controller_t 1
extern controller_t controller_GC;
extern controller_t* controller_ts[num_controller_t];

#endif // WII && !NO_BT

void init_controller_ts(void);
void assign_controller(int whichVirtual, controller_t*, int whichPhysical);
void unassign_controller(int whichVirtual);

int load_configurations(FILE*, controller_t*);
// The mappings in use, kept between starts: read at startup when Load Button Slot is
// "Last used", written when the button mapping screen is left
void load_controls_in_use(const char* path);
void save_controls_in_use(void);

// A game's mappings from WiiFlow (wfctl.h), for this session (input.c): read_player reads the
// controllers WiiFlow gave a scheme for through it, and their saved mappings stay as they are
void load_game_controls(int argc, char *argv[]);
// A WiiFlow button (WFB_*) as that controller's GetKeys sees it; 0 if it can't see it
unsigned int wfctl_mask_Classic(int b);
unsigned int wfctl_mask_WiimoteNunchuk(int b);
unsigned int wfctl_mask_GC(int b);
void save_configurations(FILE*, controller_t*);

#endif
