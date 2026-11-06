#ifndef APP_ISO_H
#define APP_ISO_H

#include "sfo.h"

/*
 * Read the disc ID and PARAM.SFO from a PSP disc image (.iso, .cso, .zso).
 * `id` receives the 9-char disc ID (e.g. ULUS10013) or "" if none.
 * Returns 0 if an ID was found.
 */
int iso_read_info(const char *path, char id[16], SfoInfo *sfo);

#endif
