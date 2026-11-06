#include <string.h>

#include "sfo.h"

static unsigned int rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned int)p[3] << 24; }
static unsigned int rd16(const unsigned char *p) { return p[0] | p[1] << 8; }

static void copy_str(char *dst, int size, const unsigned char *src, int len)
{
    int n = 0;
    while (n < len && n < size - 1 && src[n]) {
        dst[n] = (char)src[n];
        n++;
    }
    dst[n] = '\0';
}

int sfo_parse(const unsigned char *buf, int len, SfoInfo *out)
{
    memset(out, 0, sizeof(*out));
    if (len < 20 || memcmp(buf, "\0PSF", 4) != 0)
        return -1;

    unsigned int key_tab = rd32(buf + 8);
    unsigned int data_tab = rd32(buf + 12);
    unsigned int count = rd32(buf + 16);
    if (key_tab > (unsigned)len || data_tab > (unsigned)len || 20 + count * 16 > (unsigned)len)
        return -1;

    for (unsigned int i = 0; i < count; i++) {
        const unsigned char *e = buf + 20 + i * 16;
        unsigned int key_off = key_tab + rd16(e);
        unsigned int fmt = rd16(e + 2);
        unsigned int dlen = rd32(e + 4);
        unsigned int doff = data_tab + rd32(e + 12);
        if (key_off >= (unsigned)len || doff + dlen > (unsigned)len || fmt != 0x0204)
            continue; /* only UTF-8 strings */

        const char *key = (const char *)buf + key_off;
        int keymax = len - (int)key_off;
        if (strncmp(key, "DISC_ID", keymax) == 0)
            copy_str(out->disc_id, sizeof(out->disc_id), buf + doff, dlen);
        else if (strncmp(key, "TITLE", keymax) == 0)
            copy_str(out->title, sizeof(out->title), buf + doff, dlen);
        else if (strncmp(key, "CATEGORY", keymax) == 0)
            copy_str(out->category, sizeof(out->category), buf + doff, dlen);
    }
    return 0;
}
