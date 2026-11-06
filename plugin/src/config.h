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

#endif
