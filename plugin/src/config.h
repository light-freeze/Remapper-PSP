#ifndef REMAPPER_CONFIG_H
#define REMAPPER_CONFIG_H

#include "../../common/remap.h"

/* Set the config directory from the plugin's own path ("ms0:/..." / "ef0:/..."). */
void config_init(const char *plugin_path);
const char *config_dir(void);

/*
 * Find the profile assigned to `key` and load it.
 * Returns 1 if a profile was loaded, 0 if the title has no assignment, < 0 on error.
 */
int config_load_for_title(const char *key, char name[RM_NAME_MAX], RmProfile *profile);

/* The title's settings.ini (defaults if there is none). */
void config_load_settings(const char *key, RmSettings *settings);

/* Names of the title's remappings (the .txt files in profiles/<title folder>/), sorted the
 * way the app lists them. Returns how many (at most `max`). */
int config_list_profiles(const char *key, char names[][RM_NAME_MAX], int max);

/* Load one of the title's remappings. Returns 1 if loaded, 0 if not. */
int config_load_profile(const char *key, const char *name, RmProfile *profile);

#endif
