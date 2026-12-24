/**
 * Wii64 - fileBrowser-libfat.c
 * Copyright (C) 2007, 2008, 2009 Mike Slegeir
 * Copyright (C) 2007, 2008, 2009 emu_kidid
 * 
 * fileBrowser for any devices using libfat
 *
 * Wii64 homepage: http://www.emulatemii.com
 * email address: tehpola@gmail.com
 *                emukidid@gmail.com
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


#include <fat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/dir.h>
#include "fileBrowser.h"
#include "../gc_input/wfctl.h"
#ifndef HW_RVL
#include "../main/ata.h"
#endif
#include <sdcard/gcsd.h>

extern int stop;

#ifdef HW_RVL
#define DEVICE_REMOVAL_THREAD
#endif

#ifdef HW_RVL
#include <sdcard/wiisd_io.h>
#include <sdcard/gcsd.h>
#include <ogc/usbstorage.h>
static DISC_INTERFACE* frontsd = &__io_wiisd;
static DISC_INTERFACE* usb = &__io_usbstorage;
#else
#include <ogc/dvd.h>
static DISC_INTERFACE* gcloader = &__io_gcode;
// IDE-EXI adapters in the memory card slots: in the GameCube build only (main/ata.c needs
// libogc-rice's disc interface; the Wii build uses devkitPro libogc)
static DISC_INTERFACE* ideexia = &__io_ataa;
static DISC_INTERFACE* ideexib = &__io_atab;
static DISC_INTERFACE* ideexic = &__io_ata1;
#endif

// libogc-rice's priority for these threads (devkitPro libogc doesn't name one)
#ifndef LWP_PRIO_NORMAL
#define LWP_PRIO_NORMAL 64
#endif

// Threaded insertion/removal detection
#define THREAD_SLEEP 100
#define CARD_A   1
#define CARD_B   2
#define CARD_C   3
#define GCLOADER 4
#define FRONTSD  3
#define USB      3
static lwp_t removalThread __attribute__((unused)) = LWP_THREAD_NULL; // Only with DEVICE_REMOVAL_THREAD
// Shared between the removal thread and its callers (one core, so volatile
// is enough to keep each side reading the other's writes)
static volatile int rThreadRun = 0;     // requested: may the thread probe?
static volatile int rThreadPaused = 1;  // acknowledged by the thread
static sem_t rThreadSem = LWP_SEM_NULL;
static int rThreadCreated = 0;
static volatile char sdMounted  = 0;
static volatile char sdNeedsUnmount  = 0;
static volatile char fatMounted = 0;
static volatile char fatNeedsUnmount = 0;

fileBrowser_file topLevel_libfat_Auto =
	{ "\0",
	  0,
	  0,
	  0,
	  FILE_BROWSER_ATTR_DIR
	 };

fileBrowser_file topLevel_libfat_Default =
	{ "sd:/ROMS/N64", // file name
	  0, // sector
	  0, // offset
	  0, // size
	  FILE_BROWSER_ATTR_DIR
	 };
	 
fileBrowser_file topLevel_libfat =
	{ "fat:/ROMS/N64", // file name
	  0, // sector
	  0, // offset
	  0, // size
	  FILE_BROWSER_ATTR_DIR
	 };

fileBrowser_file saveDir_libfat_Default =
	{ "sd:/not64/saves",
	  0,
	  0,
	  0,
	  FILE_BROWSER_ATTR_DIR
	 };
	 
fileBrowser_file saveDir_libfat =
	{ "fat:" WFSAVES_DEFAULT "/N64/saves",	// the USB drive: in the folder of the user who is playing (fileBrowser_libfat_setSavesRoot)
	  0,
	  0,
	  0,
	  FILE_BROWSER_ATTR_DIR
	 };

static char fatSavesRoot[sizeof("fat:") + WFSAVES_MAX] = "fat:" WFSAVES_DEFAULT;

/* saves and save states: fopen doesn't make folders */
static void makeFatFolders(void)
{
  char n64[sizeof(fatSavesRoot) + 8];
  mkdir("fat:/WIIFLOW PROFILES", 0755);
  mkdir(fatSavesRoot, 0755);
  snprintf(n64, sizeof(n64), "%s/N64", fatSavesRoot);
  mkdir(n64, 0755);
  mkdir(saveDir_libfat.name, 0755);
}

/* root: wfctl_saves_root(). Before anything is saved or loaded */
void fileBrowser_libfat_setSavesRoot(const char* root)
{
  snprintf(fatSavesRoot, sizeof(fatSavesRoot), "fat:%s", root);
  snprintf(saveDir_libfat.name, sizeof(saveDir_libfat.name), "%s/N64/saves", fatSavesRoot);
}

void continueRemovalThread()
{
#ifdef DEVICE_REMOVAL_THREAD 
  if(rThreadRun)
    return;
  rThreadRun = 1;
  if(rThreadSem != LWP_SEM_NULL)
    LWP_SemPost(rThreadSem);
#endif
}

void pauseRemovalThread()
{
#ifdef DEVICE_REMOVAL_THREAD  
  if(!rThreadRun)
    return;
  rThreadRun = 0;

  // wait until the thread is between probes
  while(!rThreadPaused) usleep(THREAD_SLEEP);
#endif
}

static int devsleep = 1*1000*1000;

// Called by the removal thread between probes: blocks while paused.
// It clears rThreadPaused before checking rThreadRun, so a caller that
// pauses at the same time either stops it here or waits for its probe.
static void removalCheckPause(void)
{
  for(;;) {
    rThreadPaused = 0;
    if(rThreadRun)
      return;
    rThreadPaused = 1;
    LWP_SemWait(rThreadSem);
  }
}

static void *removalCallback (void *arg)
{
  while(devsleep > 0)
  {
      removalCheckPause();
      usleep(THREAD_SLEEP);
      devsleep -= THREAD_SLEEP;
  }

  while (1)
  {
#ifdef HW_RVL
    if(sdMounted==FRONTSD)
      if(!frontsd->isInserted()) {
        sdNeedsUnmount=FRONTSD;
        sdMounted=0;
      }
    if(fatMounted==USB)
      if(!usb->isInserted()) {
        fatNeedsUnmount=USB;
        fatMounted = 0;
      }
#endif      
      
    devsleep = 1000*1000; // 1 sec
    while(devsleep > 0)
    {
      removalCheckPause();
      usleep(THREAD_SLEEP);
      devsleep -= THREAD_SLEEP;
    }
  }
  return NULL;
}

void InitRemovalThread()
{
#ifdef DEVICE_REMOVAL_THREAD 
  if(LWP_SemInit(&rThreadSem, 0, 1) != 0)
    return;
  LWP_CreateThread (&removalThread, removalCallback, NULL, NULL, 0, LWP_PRIO_NORMAL);
  rThreadCreated = 1;
#endif
}


int fileBrowser_libfat_readDir(fileBrowser_file* file, fileBrowser_file** dir){
  
  pauseRemovalThread();
	
	DIR* dp = opendir( file->name );
	if(!dp) {
		continueRemovalThread();
		return FILE_BROWSER_ERROR;
	}
	struct dirent* ent;
	struct stat fstat;
	
	// Set everything up to read
	int num_entries = 16, i = 0;
	*dir = malloc( num_entries * sizeof(fileBrowser_file) );
	if(!*dir) {
		closedir(dp);
		continueRemovalThread();
		return FILE_BROWSER_ERROR;
	}
	// Read each entry of the directory
	while( (ent = readdir(dp)) ){
		// skip the "._name" metadata files macOS writes next to every file
		// it copies to a FAT card: they are never ROMs or saves
		if(ent->d_name[0] == '.' && ent->d_name[1] == '_')
			continue;
		// Make sure we have room for this one
		if(i == num_entries){
			fileBrowser_file* grown = realloc( *dir, 2 * num_entries * sizeof(fileBrowser_file) );
			if(!grown)
				break; // List what fits
			*dir = grown;
			num_entries *= 2;
		}
		// Skip entries whose full path does not fit
		int len = snprintf((*dir)[i].name, FILE_BROWSER_MAX_PATH_LEN, "%s/%s", file->name, ent->d_name);
		if(len < 0 || len >= FILE_BROWSER_MAX_PATH_LEN)
			continue;
		if(stat((*dir)[i].name, &fstat) != 0)
			continue;
		(*dir)[i].discoffset = 0;
		(*dir)[i].offset = 0;
		(*dir)[i].size   = fstat.st_size;
		(*dir)[i].attr   = S_ISDIR(fstat.st_mode) ? FILE_BROWSER_ATTR_DIR : 0;
		++i;
	}
	
	closedir(dp);
	continueRemovalThread();

	return i;
}

int fileBrowser_libfat_seekFile(fileBrowser_file* file, unsigned int where, unsigned int type){
	if(type == FILE_BROWSER_SEEK_SET) file->offset = where;
	else if(type == FILE_BROWSER_SEEK_CUR) file->offset += where;
	else file->offset = file->size + where;
	
	return 0;
}

int fileBrowser_libfat_readFile(fileBrowser_file* file, void* buffer, unsigned int length){
  pauseRemovalThread();
	FILE* f = fopen( file->name, "rb" );
	if(!f) {
		continueRemovalThread();
		return FILE_BROWSER_ERROR;
	}
	
	if(fseek(f, file->offset, SEEK_SET) != 0) {
		fclose(f);
		continueRemovalThread();
		return FILE_BROWSER_ERROR;
	}
	int bytes_read = fread(buffer, 1, length, f);
	if(bytes_read > 0) file->offset += bytes_read;
	
	fclose(f);
	continueRemovalThread();
	return bytes_read;
}

int fileBrowser_libfat_writeFile(fileBrowser_file* file, void* buffer, unsigned int length){
  pauseRemovalThread();
	// Writing at an offset must keep what is before it: only start a new
	// file for writes from the beginning (or when there is none yet)
	FILE* f = NULL;
	if(file->offset)
		f = fopen( file->name, "r+b" );
	if(!f)
		f = fopen( file->name, "wb" );
	if(!f) {
		continueRemovalThread();
		return FILE_BROWSER_ERROR;
	}
	
	if(fseek(f, file->offset, SEEK_SET) != 0) {
		fclose(f);
		continueRemovalThread();
		return FILE_BROWSER_ERROR;
	}
	int bytes_read = fwrite(buffer, 1, length, f);
	if(bytes_read > 0) file->offset += bytes_read;
	
	fclose(f);
	continueRemovalThread();
	return bytes_read;
}

/* call fileBrowser_libfat_init as much as you like for all devices
    - returns 0 on device not present/error
    - returns 1 on ok
*/
int fileBrowser_libfat_init(fileBrowser_file* f){
  
  int res = 0;
  
  if(!rThreadCreated) InitRemovalThread();
#ifdef HW_RVL
  if(!strncmp(f->name, "sd", 2)) {  //SD
    if(!sdMounted) {                //if there's nothing currently mounted
      pauseRemovalThread();
      if(sdNeedsUnmount==FRONTSD) {
        fatUnmount(f->name);
        sdNeedsUnmount = 0;
      }
      if(fatMountSimple("sd", frontsd)) {
        sdMounted = FRONTSD;
        res = 1;
      }
      else if(fatMountSimple("sd", &__io_gcsdb)) {	// SD Gecko in slot B, then A
        sdMounted = CARD_B;
        res = 1;
      }
      else if(fatMountSimple("sd", &__io_gcsda)) {
        sdMounted = CARD_A;
        res = 1;
      }
      continueRemovalThread();
    }
    else
      res = 1;
    if(res) {
      mkdir("sd:/not64", 0755);
      mkdir("sd:/not64/saves", 0755);
    }
  }
  else if(!strncmp(f->name, "fat", 3)) {
    if(!fatMounted) {
      pauseRemovalThread();
      if(fatNeedsUnmount==USB) {
        fatUnmount(f->name);
        fatNeedsUnmount=0;
      }
      usleep(devsleep);
      if(fatMountSimple("fat", usb)) {
        fatMounted = USB;
        res = 1;
      }
      continueRemovalThread();
    }
    else
      res = 1;
    if(res) {
      makeFatFolders();
    }
  }
#else
  if(!strncmp(f->name, "sd", 2)) {
    if(!sdMounted) {
      if(fatMountSimple("sd", get_io_gcsd2())) {
        sdMounted = CARD_C;
        res = 1;
      }
      else if(fatMountSimple("sd", get_io_gcsdb())) {
        sdMounted = CARD_B;
        res = 1;
      }
      else if(fatMountSimple("sd", get_io_gcsda())) {
        sdMounted = CARD_A;
        res = 1;
      }
      else if(fatMounted != GCLOADER && fatMountSimple("sd", gcloader)) {
        sdMounted = GCLOADER;
        res = 1;
      }
    }
    else
      res = 1;
    if(res) {
      mkdir("sd:/not64", 0755);
      mkdir("sd:/not64/saves", 0755);
    }
  }
  else if(!strncmp(f->name, "fat", 3)) {
    if(!fatMounted) {
      if(sdMounted != GCLOADER && fatMountSimple("fat", gcloader)) {
        fatMounted = GCLOADER;
        res = 1;
      }
      else if(fatMountSimple("fat", ideexic)) {
        fatMounted = CARD_C;
        res = 1;
      }
      else if(fatMountSimple("fat", ideexib)) {
        fatMounted = CARD_B;
        res = 1;
      }
      else if(fatMountSimple("fat", ideexia)) {
        fatMounted = CARD_A;
        res = 1;
      }
    }
    else
      res = 1;
    if(res) {
      makeFatFolders();
    }
  }
#endif
  if(res)
    mkdir(f->name, 0755);
  return res;
}

int fileBrowser_libfat_deinit(fileBrowser_file* f){
  //we can't support multiple device re-insertion
  //because there's no device removed callbacks
	return 0;
}


/* Special for ROM loading only */
static FILE* fd;
static char fd_path[FILE_BROWSER_MAX_PATH_LEN]; // which file fd is

int fileBrowser_libfatROM_deinit(fileBrowser_file* f){
  pauseRemovalThread();
	if(fd)
		fclose(fd);
	fd = NULL;
	fd_path[0] = 0;
	continueRemovalThread();
	
	return 0;
}
	
int fileBrowser_libfatROM_readFile(fileBrowser_file* file, void* buffer, unsigned int length){
  pauseRemovalThread();
	// Reopen if a different ROM is asked for
	if(fd && strncmp(fd_path, file->name, sizeof(fd_path))) {
		fclose(fd);
		fd = NULL;
		fd_path[0] = 0;
	}
	if(!fd) {
		fd = fopen(file->name, "rb");
		if(!fd) {
			continueRemovalThread();
			return FILE_BROWSER_ERROR;
		}
		setvbuf(fd, NULL, _IOFBF, 32*1024);
		strncpy(fd_path, file->name, sizeof(fd_path) - 1);
		fd_path[sizeof(fd_path) - 1] = 0;
	}
	
	if(fseek(fd, file->offset, SEEK_SET) != 0) {
		continueRemovalThread();
		return FILE_BROWSER_ERROR;
	}
	int bytes_read = fread(buffer, 1, length, fd);
	if(bytes_read > 0) file->offset += bytes_read;
  
	continueRemovalThread();
	return bytes_read;
}


void fileBrowser_libfat_shutdown(void){
  pauseRemovalThread();
  if(fd) { fclose(fd); fd = NULL; fd_path[0] = 0; }
#ifdef HW_RVL
  if(sdMounted) { fatUnmount("sd:"); sdMounted = 0; }
  if(fatMounted) { fatUnmount("fat:"); fatMounted = 0; }
  frontsd->shutdown();
  USBStorage_Deinitialize();
  USB_Deinitialize();
#endif
}
