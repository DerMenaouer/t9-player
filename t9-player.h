#ifndef _AUDVP_H_
#define _AUDVP_H_

#include "vmio.h"
#include "vmgraph.h"
#include "vmstdlib.h"
#include "vmchset.h"
#include "vmmm.h"
#include "vmbitstream.h"
#include "vmtimer.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* Layout & Limits */
#define MARGIN_LEFT         5
#define MARGIN_RIGHT        7
#define MARGIN_TOP          6
#define LINE_GAP            3
#define MAX_TRACKS          512
#define MAX_FILENAME_LEN    96
#define MAX_PATH_LEN        128
#define LIST_PAGE_STEP      10
#define SEEK_STEP_MS        30000U       /* 30 seconds for * and # */
#define FEED_CHUNK_BYTES    (16 * 1024)  /* 16 KB ring-buffer feed packet (~1ms SD read) */

/* 3-Mode UI State Machine */
#define UI_MODE_LIST        0
#define UI_MODE_PLAYING     1
#define UI_MODE_JUMP        2

/* Playback States */
#define PLAY_STATE_STOPPED      0
#define PLAY_STATE_PLAYING      1
#define PLAY_STATE_PAUSED       2
#define PLAY_STATE_INTERRUPTED  3

/* Output Routing Modes */
#define OUT_MODE_AUTO       0
#define OUT_MODE_SPEAKER    1

/* Folder Presets */
#define FOLDER_AUDIO        0   /* E:\Audio\ */
#define FOLDER_PODCASTS     1   /* E:\Podcasts\ */
#define FOLDER_ROOT         2   /* E:\ */

/* Binary Persistence (MRU Database) */
#define AUD_BOOKMARK_MAGIC  0x41554431  /* "AUD1" */
#define MAX_BOOKMARKS       100

typedef struct {
    VMWCHAR file_path[MAX_PATH_LEN];
    VMUINT  position_ms;
    VMUINT  duration_ms;
    VMINT   dark_mode;
    VMINT   volume;
} AudBookmarkRecord;

typedef struct {
    VMUINT32 magic;
    VMINT    count;
} AudBookmarkHeader;

typedef struct {
    VMWCHAR name[MAX_FILENAME_LEN];
    VMUINT  size;
} TrackEntry;

extern VMINT layer_hdl[1];

#endif /* _AUDVP_H_ */