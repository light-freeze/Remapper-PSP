#ifndef APP_SFO_H
#define APP_SFO_H

/* Fields we care about from a PARAM.SFO. Empty strings if missing. */
typedef struct {
    char disc_id[16];
    char title[128];
    char category[8];
} SfoInfo;

/* Parse an in-memory PARAM.SFO. Returns 0 on success. */
int sfo_parse(const unsigned char *buf, int len, SfoInfo *out);

#endif
