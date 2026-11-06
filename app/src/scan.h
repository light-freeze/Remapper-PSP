#ifndef APP_SCAN_H
#define APP_SCAN_H

#include "../../common/remap.h"

typedef enum { TITLE_PSP, TITLE_PSN, TITLE_PS1, TITLE_HOMEBREW } TitleType;

typedef struct {
    char      key[RM_KEY_MAX];   /* what titles.txt and the plugin use */
    char      name[128];
    char      path[256];
    TitleType type;
} Title;

typedef struct {
    Title *items;
    int    count;
    int    cap;
} TitleList;

/* Progress callback: called with the file being examined. */
typedef void (*ScanProgress)(const char *path, int found);

/* Scan ms0:/ef0: ISO and PSP/GAME folders. `self_dir` (the app's own folder) is skipped. */
void scan_titles(TitleList *list, const char *self_dir, ScanProgress progress);
void scan_free(TitleList *list);
const char *title_type_name(TitleType t);

#endif
