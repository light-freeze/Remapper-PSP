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
 * placeholder and the disc is read on a background thread: see scan_umd_finish. */
void scan_titles(TitleList *list, const char *self_dir, ScanProgress progress);
/* Call every frame from the UI thread. Once the UMD read is done, puts its game in
 * item 0 (an ISO of the same disc moves there instead of being listed twice) or removes
 * the placeholder. Returns 1 if the list changed: indexes past item 0 may have shifted. */
int scan_umd_finish(TitleList *list);
void scan_free(TitleList *list);
const char *title_type_name(TitleType t);

#endif
