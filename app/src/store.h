#ifndef APP_STORE_H
#define APP_STORE_H

#include "../../common/remap.h"

/*
 * Config on the memory stick (<dev>:/SEPLUGINS/remapper/):
 *   titles.txt                       <title key> = <active remapping name>
 *   profiles/<title folder>/<name>.txt   that title's remappings (any number)
 *   profiles/<title folder>/settings.ini that title's settings (in-game switching)
 * A title's remappings live in its own folder, so they're never shared with
 * another title.
 */

typedef struct {
    char key[RM_KEY_MAX];
    char profile[RM_NAME_MAX];
} Assignment;

typedef struct {
    char        dir[64];         /* e.g. "ms0:/SEPLUGINS/remapper/" */
    Assignment *assign;
    int         assign_count, assign_cap;

    /* Remappings of one title, loaded by store_load_game(). */
    char        game_key[RM_KEY_MAX];
    char      (*profiles)[RM_NAME_MAX];
    int         profile_count, profile_cap;

    int         plugin_status;   /* see PLUGIN_* */
} Store;

enum { PLUGIN_NOT_FOUND, PLUGIN_DISABLED, PLUGIN_ENABLED, PLUGIN_NO_POPS };

int  store_init(Store *s);
void store_free(Store *s);

/* Which remapping a title uses (titles.txt). Changes are written immediately. */
const char *store_get_assignment(const Store *s, const char *key);
int  store_set_assignment(Store *s, const char *key, const char *profile); /* NULL/"" = none */

/* Remappings of the title last passed to store_load_game(). */
void store_load_game(Store *s, const char *key);
int  store_profile_exists(const Store *s, const char *name);
int  store_load_profile(const Store *s, const char *name, RmProfile *p);
int  store_save_profile(Store *s, const char *name, const RmProfile *p);
int  store_delete_profile(Store *s, const char *name);              /* stops using it if active */
int  store_rename_profile(Store *s, const char *from, const char *to); /* keeps it active */

/* Settings of the title last passed to store_load_game() (defaults if none saved). */
void store_load_settings(const Store *s, RmSettings *out);
int  store_save_settings(Store *s, const RmSettings *in);

/* sceIo error code from the last failed write (0 if unknown). */
int  store_last_error(void);

/* Make `in` safe as a FAT file name; returns 0 if result is non-empty. */
int  store_sanitize_name(const char *in, char out[RM_NAME_MAX]);

#endif
