#ifndef APP_SCAN_H
#define APP_SCAN_H

#include "../../common/remap.h"

typedef enum { TITLE_PSP, TITLE_PSN, TITLE_PS1, TITLE_HOMEBREW } TitleType;

typedef struct {
    char      key[RM_KEY_MAX];   /* what titles.txt and the plugin use */
    char      name[128];
    char      path[256];
    TitleType type;
    int       in_drive;          /* the disc in the UMD drive (shown first, tagged "UMD") */
    int       pending;           /* placeholder while the UMD is read: no key, can't be opened */
} Title;

typedef struct {
    Title *items;
    int    count;
    int    cap;
} TitleList;

/* Progress callback: called with the file being examined. */
typedef void (*ScanProgress)(const char *path, int found);

/* Scan ms0:/ef0: ISO and PSP/GAME folders. `self_dir` (the app's own folder) is skipped.
 * If a disc is in the UMD drive (and ARK hasn't disabled the drive), item 0 is a pending
 * placeholder and the disc is read on a background thread: see scan_umd_update. */
void scan_titles(TitleList *list, const char *self_dir, ScanProgress progress);
/*
 * Call every frame from the UI thread; the only place the list changes after the scan.
 * - A finished UMD read puts its game in item 0 (an ISO of the same disc moves there
 *   instead of being listed twice) or removes the placeholder.
 * - Twice a second it checks the drive (never spinning it up). A disc inserted gets a
 *   placeholder and a read; a disc ejected loses its row (an ISO of it goes back to its
 *   sorted place). `row0_open`: item 0 is open in a picker or editor, so an ejection
 *   waits until it's closed.
 * Returns 1 if the list changed: any index may have shifted.
 */
int scan_umd_update(TitleList *list, int row0_open);
void scan_free(TitleList *list);
const char *title_type_name(TitleType t);

#endif
