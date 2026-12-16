/**
 * Wii64 - FileBrowserFrame.cpp
 * Copyright (C) 2009, 2010 sepp256
 *
 * Wii64 homepage: http://www.emulatemii.com
 * email address: sepp256@gmail.com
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

#include <math.h>
#include <cstdlib>
#include <string.h>
#include <strings.h>
#include <string>
#include <vector>
#include <algorithm>
#include "MenuContext.h"
#include "FileBrowserFrame.h"
#include "../libgui/Button.h"
#include "../libgui/resources.h"
#include "../libgui/MessageBox.h"
#include "../libgui/FocusManager.h"
#include "../libgui/CursorManager.h"

extern "C" {
#include "../fileBrowser/fileBrowser.h"
#include "../fileBrowser/fileBrowser-libfat.h"
#include "../fileBrowser/fileBrowser-DVD.h"
#include "../fileBrowser/fileBrowser-CARD.h"
#include "../fileBrowser/fileBrowser-SMB.h"
#include "../main/rom.h"
#include "../main/gc_dvd.h"
#include "../main/ROM-Cache.h"
#include "../main/wii64config.h"
}

void Func_PrevPage();
void Func_NextPage();
void Func_ReturnFromFileBrowserFrame();
void Func_Select1();
void Func_Select2();
void Func_Select3();
void Func_Select4();
void Func_Select5();
void Func_Select6();
void Func_Select7();
void Func_Select8();
void Func_Select9();
void Func_Select10();

#define NUM_FRAME_BUTTONS 12
#define NUM_FILE_SLOTS 10
#define FRAME_BUTTONS fileBrowserFrameButtons
#define FRAME_STRINGS fileBrowserFrameStrings

static char FRAME_STRINGS[3][5] =
	{ "Prev",
	  "Next",
	  ""};


struct ButtonInfo
{
	menu::Button	*button;
	int				buttonStyle;
	char*			buttonString;
	float			x;
	float			y;
	float			width;
	float			height;
	int				focusUp;
	int				focusDown;
	int				focusLeft;
	int				focusRight;
	ButtonFunc		clickedFunc;
	ButtonFunc		returnFunc;
} FRAME_BUTTONS[NUM_FRAME_BUTTONS] =
{ //	button	buttonStyle		buttonString		x		y		width	height	Up	Dwn	Lft	Rt	clickFunc		returnFunc
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[0],	 35.0,	220.0,	 70.0,	40.0,	-1,	-1,	-1,	 2,	Func_PrevPage,	Func_ReturnFromFileBrowserFrame }, // Prev
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[1],	535.0,	220.0,	 70.0,	40.0,	-1,	-1,	 2,	-1,	Func_NextPage,	Func_ReturnFromFileBrowserFrame }, // Next
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[2],	120.0,	 40.0,	400.0,	35.0,	11,	 3,	 0,	 1,	Func_Select1,	Func_ReturnFromFileBrowserFrame }, // File Button 1
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[2],	120.0,	 80.0,	400.0,	35.0,	 2,	 4,	 0,	 1,	Func_Select2,	Func_ReturnFromFileBrowserFrame }, // File Button 2
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[2],	120.0,	120.0,	400.0,	35.0,	 3,	 5,	 0,	 1,	Func_Select3,	Func_ReturnFromFileBrowserFrame }, // File Button 3
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[2],	120.0,	160.0,	400.0,	35.0,	 4,	 6,	 0,	 1,	Func_Select4,	Func_ReturnFromFileBrowserFrame }, // File Button 4
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[2],	120.0,	200.0,	400.0,	35.0,	 5,	 7,	 0,	 1,	Func_Select5,	Func_ReturnFromFileBrowserFrame }, // File Button 5
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[2],	120.0,	240.0,	400.0,	35.0,	 6,	 8,	 0,	 1,	Func_Select6,	Func_ReturnFromFileBrowserFrame }, // File Button 6
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[2],	120.0,	280.0,	400.0,	35.0,	 7,	 9,	 0,	 1,	Func_Select7,	Func_ReturnFromFileBrowserFrame }, // File Button 7
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[2],	120.0,	320.0,	400.0,	35.0,	 8,	10,	 0,	 1,	Func_Select8,	Func_ReturnFromFileBrowserFrame }, // File Button 8
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[2],	120.0,	360.0,	400.0,	35.0,	 9,	11,	 0,	 1,	Func_Select9,	Func_ReturnFromFileBrowserFrame }, // File Button 9
	{	NULL,	BTN_A_NRM,	FRAME_STRINGS[2],	120.0,	400.0,	400.0,	35.0,	10,	 2,	 0,	 1,	Func_Select10,	Func_ReturnFromFileBrowserFrame }, // File Button 10
};

FileBrowserFrame::FileBrowserFrame()
{
	for (int i = 0; i < 4; i++)
	{
		previousButtonsGC[i] = 0;
		previousButtonsWii[i] = 0;
	}
	for (int i = 0; i < NUM_FRAME_BUTTONS; i++)
		FRAME_BUTTONS[i].button = new menu::Button(FRAME_BUTTONS[i].buttonStyle, &FRAME_BUTTONS[i].buttonString, 
										FRAME_BUTTONS[i].x, FRAME_BUTTONS[i].y, 
										FRAME_BUTTONS[i].width, FRAME_BUTTONS[i].height);

	for (int i = 0; i < NUM_FRAME_BUTTONS; i++)
	{
		if (FRAME_BUTTONS[i].focusUp != -1) FRAME_BUTTONS[i].button->setNextFocus(menu::Focus::DIRECTION_UP, FRAME_BUTTONS[FRAME_BUTTONS[i].focusUp].button);
		if (FRAME_BUTTONS[i].focusDown != -1) FRAME_BUTTONS[i].button->setNextFocus(menu::Focus::DIRECTION_DOWN, FRAME_BUTTONS[FRAME_BUTTONS[i].focusDown].button);
		if (FRAME_BUTTONS[i].focusLeft != -1) FRAME_BUTTONS[i].button->setNextFocus(menu::Focus::DIRECTION_LEFT, FRAME_BUTTONS[FRAME_BUTTONS[i].focusLeft].button);
		if (FRAME_BUTTONS[i].focusRight != -1) FRAME_BUTTONS[i].button->setNextFocus(menu::Focus::DIRECTION_RIGHT, FRAME_BUTTONS[FRAME_BUTTONS[i].focusRight].button);
		FRAME_BUTTONS[i].button->setActive(true);
		if (FRAME_BUTTONS[i].clickedFunc) FRAME_BUTTONS[i].button->setClicked(FRAME_BUTTONS[i].clickedFunc);
		if (FRAME_BUTTONS[i].returnFunc) FRAME_BUTTONS[i].button->setReturn(FRAME_BUTTONS[i].returnFunc);
		add(FRAME_BUTTONS[i].button);
		menu::Cursor::getInstance().addComponent(this, FRAME_BUTTONS[i].button, FRAME_BUTTONS[i].x, 
												FRAME_BUTTONS[i].x+FRAME_BUTTONS[i].width, FRAME_BUTTONS[i].y, 
												FRAME_BUTTONS[i].y+FRAME_BUTTONS[i].height);
	}

	for (int i = 2; i < NUM_FRAME_BUTTONS; i++)
	{
		FRAME_BUTTONS[i].button->setLabelMode(menu::Button::LABEL_SCROLLONFOCUS);
		FRAME_BUTTONS[i].button->setLabelScissor(6);
	}

	setDefaultFocus(FRAME_BUTTONS[2].button);
	setBackFunc(Func_ReturnFromFileBrowserFrame);
	setEnabled(true);

}

FileBrowserFrame::~FileBrowserFrame()
{
	for (int i = 0; i < NUM_FRAME_BUTTONS; i++)
	{
		menu::Cursor::getInstance().removeComponent(this, FRAME_BUTTONS[i].button);
		delete FRAME_BUTTONS[i].button;
	}

}

/* The game list.

   The ROM folder and the folders directly inside it (not on DVD) are
   searched for ROMs: .z64, .v64, .n64 and .zip files. Every other file is
   hidden, and the list never leaves the ROM folder.

   The list shows each ROM's file name without its extension and without
   the bracketed tags after the title ("(USA)", "[!]"), unless two games
   would then look alike: those keep their tags, and then their folder's
   name. */

struct GameEntry
{
	fileBrowser_file file;
	std::string      folder;
	std::string      fullName;   // the file name without its extension
	std::string      title;      // what the list shows
};

static std::vector<GameEntry> games;
static int  num_entries;
static int  current_page;
static int  max_page;
static int  focus_slot;
// what loadROM was given: the ROM cache may keep reading it after the list
// has been rebuilt (ROM-Cache.c streams from it)
static fileBrowser_file loadedRomFile;

void fileBrowserFrame_OpenDirectory(fileBrowser_file* dir);
void fileBrowserFrame_Error(fileBrowser_file* dir, int error_code);
void fileBrowserFrame_FillPage();
void fileBrowserFrame_LoadFile(int i);

static void flipPage(int step)
{
	if (max_page <= 0) return;
	current_page = (max_page + current_page + step) % max_page;
	focus_slot = 0;
	fileBrowserFrame_FillPage();
	menu::Focus::getInstance().clearPrimaryFocus();
}

void FileBrowserFrame::drawChildren(menu::Graphics &gfx)
{
	if(isVisible())
	{
#ifdef HW_RVL
		WPADData* wpad = menu::Input::getInstance().getWpad();
#endif
		// No list to page through (an error message is up while the
		// folder couldn't be read): ignore the paging buttons
		const bool haveList = !menu::MessageBox::getInstance().getActive() &&
		                      num_entries > 0 && max_page > 0;
		for (int i=0; haveList && i<4; i++)
		{
			u16 currentButtonsGC = PAD_ButtonsHeld(i);
#ifdef HW_RVL
			u32 currentButtonsWii = WPAD_ButtonsHeld(i);
#endif
			if (currentButtonsGC ^ previousButtonsGC[i])
			{
				u16 currentButtonsDownGC = (currentButtonsGC ^ previousButtonsGC[i]) & currentButtonsGC;
				previousButtonsGC[i] = currentButtonsGC;
				if (currentButtonsDownGC & PAD_BUTTON_R)
					flipPage(+1);
				else if (currentButtonsDownGC & PAD_BUTTON_L)
					flipPage(-1);
				break;
			}
#ifdef HW_RVL
			else if (currentButtonsWii ^ previousButtonsWii[i])
			{
				u32 currentButtonsDownWii = (currentButtonsWii ^ previousButtonsWii[i]) & currentButtonsWii;
				previousButtonsWii[i] = currentButtonsWii;
				u32 next, prev;
				switch (wpad[i].exp.type)
				{
				case WPAD_EXP_CLASSIC:
				case WPAD_EXP_WIIUPRO:
					next = WPAD_CLASSIC_BUTTON_FULL_R | WPAD_CLASSIC_BUTTON_ZR;
					prev = WPAD_CLASSIC_BUTTON_FULL_L | WPAD_CLASSIC_BUTTON_ZL;
					break;
				case WPAD_EXP_NES:
				case WPAD_EXP_SNES:
				case WPAD_EXP_N64:
					next = WPAD_SNES_BUTTON_R;
					prev = WPAD_SNES_BUTTON_L;
					break;
				case WPAD_EXP_GC:
					next = WPAD_GC_BUTTON_R;
					prev = WPAD_GC_BUTTON_L;
					break;
				default:
					next = WPAD_BUTTON_PLUS;
					prev = WPAD_BUTTON_MINUS;
					break;
				}
				if (currentButtonsDownWii & next)
					flipPage(+1);
				else if (currentButtonsDownWii & prev)
					flipPage(-1);
				break;
			}
#endif //HW_RVL
		}

		//Draw buttons
		menu::ComponentList::const_iterator iteration;
		for (iteration = componentList.begin(); iteration != componentList.end(); iteration++)
		{
			(*iteration)->draw(gfx);
		}
	}
}

void Func_PrevPage()
{
	if(current_page > 0) current_page -= 1;
	focus_slot = 0;
	fileBrowserFrame_FillPage();
	// the Prev button may have just been turned off while focused
	menu::Focus::getInstance().clearPrimaryFocus();
}

void Func_NextPage()
{
	if(current_page+1 < max_page) current_page +=1;
	focus_slot = 0;
	fileBrowserFrame_FillPage();
	// the Next button may have just been turned off while focused
	menu::Focus::getInstance().clearPrimaryFocus();
}

extern MenuContext *pMenuContext;

void Func_ReturnFromFileBrowserFrame()
{
	pMenuContext->setActiveFrame(MenuContext::FRAME_MAIN);
}

void Func_Select1() { fileBrowserFrame_LoadFile((current_page*NUM_FILE_SLOTS) + 0); }

void Func_Select2() { fileBrowserFrame_LoadFile((current_page*NUM_FILE_SLOTS) + 1); }

void Func_Select3() { fileBrowserFrame_LoadFile((current_page*NUM_FILE_SLOTS) + 2); }

void Func_Select4() { fileBrowserFrame_LoadFile((current_page*NUM_FILE_SLOTS) + 3); }

void Func_Select5() { fileBrowserFrame_LoadFile((current_page*NUM_FILE_SLOTS) + 4); }

void Func_Select6() { fileBrowserFrame_LoadFile((current_page*NUM_FILE_SLOTS) + 5); }

void Func_Select7() { fileBrowserFrame_LoadFile((current_page*NUM_FILE_SLOTS) + 6); }

void Func_Select8() { fileBrowserFrame_LoadFile((current_page*NUM_FILE_SLOTS) + 7); }

void Func_Select9() { fileBrowserFrame_LoadFile((current_page*NUM_FILE_SLOTS) + 8); }

void Func_Select10() { fileBrowserFrame_LoadFile((current_page*NUM_FILE_SLOTS) + 9); }


static const char* filenameFromAbsPath(const char* absPath)
{
	const char* filename = absPath;
	// Here we want to extract from the absolute path
	//   just the filename
	// First we move the pointer all the way to the end
	//   of the the string so we can work our way back
	while( *filename ) ++filename;
	// Now, just move it back to the last '/' or the start
	//   of the string
	while( filename != absPath && (*(filename-1) != '\\' && *(filename-1) != '/'))
		--filename;
	return filename;
}

int loadROM(fileBrowser_file*);

// ---- scanning ----

static bool onDVD()
{
	return romFile_readDir == fileBrowser_DVD_readDir;
}

static bool hasExtension(const char* name, const char* ext)
{
	size_t n = strlen(name), e = strlen(ext);
	return n > e && !strcasecmp(name + n - e, ext);
}

static bool isRomName(const char* name)
{
	return hasExtension(name, ".z64") || hasExtension(name, ".v64") ||
	       hasExtension(name, ".n64") || hasExtension(name, ".zip");
}

// collapse runs of spaces and drop separators left at either end
static void tidyName(std::string& s)
{
	std::string out;
	for (size_t i = 0; i < s.size(); i++)
		if (!(s[i] == ' ' && (out.empty() || out[out.size()-1] == ' ')))
			out += s[i];
	while (!out.empty() && (out[out.size()-1] == ' ' || out[out.size()-1] == '-' ||
	                        out[out.size()-1] == '_' || out[out.size()-1] == ','))
		out.erase(out.size()-1);
	s = out;
}

// the name without the bracketed tags that follow the title
static std::string plainTitle(std::string s)
{
	for (;;)
	{
		tidyName(s);
		if (s.empty()) break;
		const char last = s[s.size()-1];
		if (last != ')' && last != ']') break;
		const size_t open = s.rfind(last == ')' ? '(' : '[');
		if (open == std::string::npos || open == 0) break;
		s.erase(open);
	}
	return s;
}

static void addRom(const fileBrowser_file& file, const char* folder)
{
	GameEntry game;
	memcpy(&game.file, &file, sizeof(game.file));
	game.folder = folder;
	game.fullName = filenameFromAbsPath(file.name);
	const size_t dot = game.fullName.rfind('.');
	if (dot != std::string::npos && dot > 0)
		game.fullName.erase(dot);
	games.push_back(game);
}

// lists the ROMs in dir and, when descend is set, in its folders; returns
// what romFile_readDir returned for dir
static int scanFolder(fileBrowser_file* dir, bool descend)
{
	fileBrowser_file* entries = NULL;
	const int n = romFile_readDir(dir, &entries);
	for (int i = 0; i < n; i++)
	{
		const char* name = filenameFromAbsPath(entries[i].name);
		if (name[0] == '.' || name[0] == '\0')
			continue;   // ".", "..", hidden files and macOS metadata
		if (entries[i].attr & FILE_BROWSER_ATTR_DIR)
		{
			if (descend)
			{
				fileBrowser_file sub;
				memcpy(&sub, &entries[i], sizeof(sub));
				scanFolder(&sub, false);
			}
		}
		else if (isRomName(name))
			addRom(entries[i], dir->name);
	}
	if (entries) free(entries);
	return n;
}

static bool gameBefore(const GameEntry& a, const GameEntry& b)
{
	const int c = strcasecmp(a.title.c_str(), b.title.c_str());
	if (c != 0)
		return c < 0;
	return strcasecmp(a.file.name, b.file.name) < 0;
}

static void nameGames()
{
	for (size_t g = 0; g < games.size(); g++)
	{
		games[g].title = plainTitle(games[g].fullName);
		if (games[g].title.empty())
			games[g].title = games[g].fullName;
	}
	// games that would look alike keep their tags ("(USA)", "(Europe)"),
	// and then their folder's name
	for (int pass = 0; pass < 2; pass++)
	{
		std::vector<bool> clash(games.size(), false);
		for (size_t a = 0; a < games.size(); a++)
			for (size_t b = a + 1; b < games.size(); b++)
				if (!strcasecmp(games[a].title.c_str(), games[b].title.c_str()))
					clash[a] = clash[b] = true;
		for (size_t g = 0; g < games.size(); g++)
			if (clash[g])
			{
				if (pass == 0)
					games[g].title = games[g].fullName;
				else
					games[g].title += std::string(" (") +
						filenameFromAbsPath(games[g].folder.c_str()) + ")";
			}
	}
	std::sort(games.begin(), games.end(), gameBefore);
}

// ---- the list ----

// the labels point into games: blank them before it changes
static void clearButtons()
{
	for (int i = 0; i < NUM_FRAME_BUTTONS; i++)
		FRAME_BUTTONS[i].button->setActive(false);
	for (int i = 0; i < NUM_FILE_SLOTS; i++)
		FRAME_BUTTONS[i+2].buttonString = FRAME_STRINGS[2];
}

void fileBrowserFrame_OpenDirectory(fileBrowser_file* dir)
{
	clearButtons();
	games.clear();
	num_entries = 0;
	max_page = 0;
	current_page = 0;
	focus_slot = 0;

	// folders inside folders aren't searched; nor are DVD folders, where
	// a file can only be opened from the folder read last
	const int ret = scanFolder(dir, !onDVD());
	if (ret < 0)
	{
		games.clear();
		fileBrowserFrame_Error(dir, ret);
		return;
	}
	if (games.empty())
	{
		char msg[384];
		snprintf(msg, sizeof(msg), "No games found in %s\n\n"
		         "Put .z64, .v64, .n64 or .zip ROMs in this\n"
		         "folder or in a folder directly inside it.", dir->name);
		menu::MessageBox::getInstance().setMessage(msg);
		pMenuContext->setActiveFrame(MenuContext::FRAME_MAIN);
		return;
	}
	nameGames();

	num_entries = (int)games.size();
	max_page = (num_entries + NUM_FILE_SLOTS - 1) / NUM_FILE_SLOTS;
	fileBrowserFrame_FillPage();
	menu::Focus::getInstance().clearPrimaryFocus();
}

void fileBrowserFrame_Error(fileBrowser_file* dir, int error_code)
{
	char feedback_string[256];
	clearButtons();
	if(error_code == NO_HW_ACCESS) {
  	sprintf(feedback_string,"DVDX v2 not found");
	}
	else if(error_code == NO_DISC) {
  	sprintf(feedback_string,"NO Disc Inserted");
	}
	else if(error_code == SMB_NETINITERR) {
  	sprintf(feedback_string,"Network not yet initialized");
	}
	else if(error_code == SMB_SMBCFGERR) {
  	sprintf(feedback_string,"SMB not configured");
	}
	else if(error_code == SMB_SMBERR) {
  	sprintf(feedback_string,"SMB failed to connect");
	}
	else if(dir && dir->name[0] != '\0')
	  snprintf(feedback_string,sizeof(feedback_string),"Error opening directory \"%s\"",&dir->name[0]);
	else
	  strcpy(feedback_string,"An error occured");
	pMenuContext->setActiveFrame(MenuContext::FRAME_MAIN);
	menu::MessageBox::getInstance().setMessage(feedback_string);
}

void fileBrowserFrame_FillPage()
{
	//Restore next focus directions for top item in list
	FRAME_BUTTONS[2].button->setNextFocus(menu::Focus::DIRECTION_UP, FRAME_BUTTONS[FRAME_BUTTONS[2].focusUp].button);
	FRAME_BUTTONS[2].button->setNextFocus(menu::Focus::DIRECTION_DOWN, FRAME_BUTTONS[FRAME_BUTTONS[2].focusDown].button);

	//disable all buttons
	for (int i = 0; i < NUM_FRAME_BUTTONS; i++)
	{
		FRAME_BUTTONS[i].button->setActive(false);
		FRAME_BUTTONS[i].button->setLabelColor((GXColor) {255,255,255,255});
	}
	//set entries according to page
	int shown = 0;
	for (int i = 0; i < NUM_FILE_SLOTS; i++)
	{
		const int k = (current_page*NUM_FILE_SLOTS) + i;
		if (k < num_entries)
		{
			FRAME_BUTTONS[i+2].buttonString = (char*)games[k].title.c_str();
			FRAME_BUTTONS[i+2].button->setClicked(FRAME_BUTTONS[i+2].clickedFunc);
			FRAME_BUTTONS[i+2].button->setActive(true);
			shown++;
		}
		else
			FRAME_BUTTONS[i+2].buttonString = FRAME_STRINGS[2];
	}
	if (shown < 2)
	{ //NULL out up/down focus if there's only one item in list
		FRAME_BUTTONS[2].button->setNextFocus(menu::Focus::DIRECTION_UP, NULL);
		FRAME_BUTTONS[2].button->setNextFocus(menu::Focus::DIRECTION_DOWN, NULL);
	}
	//activate next/prev buttons
	if (current_page > 0) FRAME_BUTTONS[0].button->setActive(true);
	if (current_page+1 < max_page) FRAME_BUTTONS[1].button->setActive(true);
	int focus = (focus_slot >= 0 && focus_slot < shown) ? focus_slot : 0;
	pMenuContext->getFrame(MenuContext::FRAME_FILEBROWSER)->setDefaultFocus(FRAME_BUTTONS[focus+2].button);
}

extern BOOL hasLoadedROM;
extern int rom_length;
extern int autoLoadedSave;
void Func_PlayGame();
void Func_SetPlayGame();

// loads loadedRomFile; shownName is for messages
static void loadRomFile(const char* shownName)
{
	char feedback_string[256];
	int ret = loadROM( &loadedRomFile );

	if(!ret){	// If the read succeeded.
		if(skipMenu){
			pMenuContext->setActiveFrame(MenuContext::FRAME_MAIN);
			Func_SetPlayGame();
			Func_PlayGame();
			return;
		}

		snprintf(feedback_string, 36, "Loaded %s", shownName);

		char RomInfo[512] = "";
		char buffer [300];
		char buffer2 [50];
		strcat(RomInfo,feedback_string);
		snprintf(buffer,sizeof(buffer),"\n\nRom name: %s\n",ROM_SETTINGS.goodname);
		strncat(RomInfo,buffer,sizeof(RomInfo)-strlen(RomInfo)-1);
		snprintf(buffer,sizeof(buffer),"Rom size: %d Mb\n",rom_length/1024/1024);
		strncat(RomInfo,buffer,sizeof(RomInfo)-strlen(RomInfo)-1);
		if(ROM_HEADER.Manufacturer_ID == 'N') snprintf(buffer,sizeof(buffer),"Manufacturer: Nintendo\n");
		else snprintf(buffer,sizeof(buffer),"Manufacturer: %x\n", ROM_HEADER.Manufacturer_ID);
		strncat(RomInfo,buffer,sizeof(RomInfo)-strlen(RomInfo)-1);
		countrycodestring(ROM_HEADER.Country_code&0xFF, buffer2);
		snprintf(buffer,sizeof(buffer),"Country: %s\n",buffer2);
		strncat(RomInfo,buffer,sizeof(RomInfo)-strlen(RomInfo)-1);
		switch (autoLoadedSave)
		{
		case NATIVESAVEDEVICE_NONE:
			break;
		case NATIVESAVEDEVICE_SD:
			strncat(RomInfo,"\nFound & loaded save from SD card\n",sizeof(RomInfo)-strlen(RomInfo)-1);
			break;
		case NATIVESAVEDEVICE_FAT:
			strncat(RomInfo,"\nFound & loaded save from FAT device\n",sizeof(RomInfo)-strlen(RomInfo)-1);
			break;
		case NATIVESAVEDEVICE_CARDA:
			strncat(RomInfo,"\nFound & loaded save from Memory Card A\n",sizeof(RomInfo)-strlen(RomInfo)-1);
			break;
		case NATIVESAVEDEVICE_CARDB:
			strncat(RomInfo,"\nFound & loaded save from Memory Card B\n",sizeof(RomInfo)-strlen(RomInfo)-1);
			break;
		}
		autoLoadedSave = NATIVESAVEDEVICE_NONE;

		menu::MessageBox::getInstance().setMessage(RomInfo);
		pMenuContext->setActiveFrame(MenuContext::FRAME_MAIN);
		Func_SetPlayGame();
	}
	else		// If not.
	{
		switch(ret) {
		case ROM_CACHE_ERROR_READ:
			strcpy(feedback_string,"A read error occured");
			break;
		case ROM_CACHE_INVALID_ROM:
			strcpy(feedback_string,"Invalid ROM type");
			break;
		default:
			strcpy(feedback_string,"An error has occured");
			break;
		}

		menu::MessageBox::getInstance().setMessage(feedback_string);
	}
}

void fileBrowserFrame_LoadFile(int i)
{
	if (i < 0 || i >= num_entries)
		return;
	memcpy(&loadedRomFile, &games[i].file, sizeof(loadedRomFile));
	std::string shown = games[i].title;
	loadRomFile(shown.c_str());
}

// A launcher (WiiFlow's rompath argument) names the ROM's full path: read
// its folder and load the file named exactly, or failing that the file
// with the same name, so a path written slightly differently still works
void fileBrowserFrame_AutoLoadFile(char* path)
{
	fileBrowser_file* entries = NULL;
	const int n = romFile_readDir(romFile_topLevel, &entries);
	int found = -1;
	for (int i = 0; found < 0 && i < n; i++)
		if (!(entries[i].attr & FILE_BROWSER_ATTR_DIR) && !strcasecmp(entries[i].name, path))
			found = i;
	for (int i = 0; found < 0 && i < n; i++)
		if (!(entries[i].attr & FILE_BROWSER_ATTR_DIR) &&
		    !strcasecmp(filenameFromAbsPath(entries[i].name), filenameFromAbsPath(path)))
			found = i;
	if (found < 0)
	{
		if (entries) free(entries);
		char msg[384];
		snprintf(msg, sizeof(msg), "Couldn't find the game to start:\n%s", path);
		menu::MessageBox::getInstance().setMessage(msg);
		return;
	}
	memcpy(&loadedRomFile, &entries[found], sizeof(loadedRomFile));
	free(entries);
	loadRomFile(filenameFromAbsPath(loadedRomFile.name));
}
