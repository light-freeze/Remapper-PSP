/*
 * Minimal read-only access to PSP disc images: plain ISO, CSO (v1/v2, deflate
 * + LZ4) and ZSO (LZ4). Only reads the few sectors needed to get the disc ID
 * and PSP_GAME/PARAM.SFO.
 */
#include <pspiofilemgr.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include <lz4.h>

#include "../../common/remap.h"
#include "iso.h"

#define SECTOR 2048
#define MAX_SFO (64 * 1024)

typedef enum { IMG_ISO, IMG_CSO, IMG_ZSO } ImgType;

typedef struct {
    SceUID fd;
    ImgType type;
    unsigned int block_size;
    unsigned int align;
    unsigned int version;
    unsigned int total_blocks;
    unsigned char *cbuf;   /* compressed block */
    unsigned char *dbuf;   /* decompressed block */
    int cached_block;
} Img;

static unsigned int rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned int)p[3] << 24; }

static int read_at(SceUID fd, unsigned long long off, void *buf, int len)
{
    if (sceIoLseek(fd, (SceOff)off, PSP_SEEK_SET) < 0)
        return -1;
    return sceIoRead(fd, buf, len);
}

static int img_open(Img *img, const char *path)
{
    memset(img, 0, sizeof(*img));
    img->cached_block = -1;
    img->fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (img->fd < 0)
        return -1;

    unsigned char hdr[24];
    if (read_at(img->fd, 0, hdr, sizeof(hdr)) != sizeof(hdr))
        return -1;

    if (memcmp(hdr, "CISO", 4) == 0 || memcmp(hdr, "ZISO", 4) == 0) {
        img->type = hdr[0] == 'C' ? IMG_CSO : IMG_ZSO;
        unsigned long long total = rd32(hdr + 8) | (unsigned long long)rd32(hdr + 12) << 32;
        img->block_size = rd32(hdr + 16);
        img->version = hdr[20];
        img->align = hdr[21];
        if (img->block_size < SECTOR || img->block_size > 1024 * 1024 || img->align > 16)
            return -1;
        img->total_blocks = (unsigned int)((total + img->block_size - 1) / img->block_size);
        img->cbuf = malloc(img->block_size + 64);
        img->dbuf = malloc(img->block_size);
        if (!img->cbuf || !img->dbuf)
            return -1;
    } else {
        img->type = IMG_ISO;
    }
    return 0;
}

static void img_close(Img *img)
{
    if (img->fd >= 0) sceIoClose(img->fd);
    free(img->cbuf);
    free(img->dbuf);
}

static int load_block(Img *img, unsigned int block)
{
    if ((int)block == img->cached_block)
        return 0;
    if (block >= img->total_blocks)
        return -1;

    unsigned char idx[8];
    if (read_at(img->fd, 24ULL + block * 4ULL, idx, 8) != 8)
        return -1;
    unsigned int e0 = rd32(idx), e1 = rd32(idx + 4);
    unsigned long long off = (unsigned long long)(e0 & 0x7FFFFFFF) << img->align;
    unsigned long long end = (unsigned long long)(e1 & 0x7FFFFFFF) << img->align;
    if (end <= off)
        return -1;
    unsigned int csize = (unsigned int)(end - off);
    if (csize > img->block_size + 64)
        csize = img->block_size + 64;

    int n = read_at(img->fd, off, img->cbuf, csize);
    if (n <= 0)
        return -1;

    int flag = (e0 & 0x80000000) != 0;
    enum { RAW, DEFLATE, LZ4 } method;
    if (img->type == IMG_ZSO)
        method = flag ? RAW : LZ4;
    else if (img->version >= 2)
        method = csize >= img->block_size ? RAW : (flag ? LZ4 : DEFLATE);
    else
        method = flag ? RAW : DEFLATE;

    if (method == RAW) {
        if (n < (int)img->block_size) return -1;
        memcpy(img->dbuf, img->cbuf, img->block_size);
    } else if (method == LZ4) {
        if (LZ4_decompress_safe((const char *)img->cbuf, (char *)img->dbuf, n, img->block_size) < 0)
            return -1;
    } else {
        z_stream z;
        memset(&z, 0, sizeof(z));
        if (inflateInit2(&z, -15) != Z_OK)
            return -1;
        z.next_in = img->cbuf;
        z.avail_in = n;
        z.next_out = img->dbuf;
        z.avail_out = img->block_size;
        int r = inflate(&z, Z_FINISH);
        inflateEnd(&z);
        if (r != Z_STREAM_END && r != Z_OK && r != Z_BUF_ERROR)
            return -1;
    }
    img->cached_block = block;
    return 0;
}

static int img_read(Img *img, unsigned long long off, unsigned char *buf, int len)
{
    if (img->type == IMG_ISO)
        return read_at(img->fd, off, buf, len) == len ? 0 : -1;

    while (len > 0) {
        unsigned int block = (unsigned int)(off / img->block_size);
        unsigned int inner = (unsigned int)(off % img->block_size);
        int chunk = img->block_size - inner;
        if (chunk > len) chunk = len;
        if (load_block(img, block) < 0)
            return -1;
        memcpy(buf, img->dbuf + inner, chunk);
        buf += chunk;
        off += chunk;
        len -= chunk;
    }
    return 0;
}

/* Find `name` in the directory at (lba, size). Returns 0 and the entry's extent. */
static int dir_find(Img *img, unsigned int lba, unsigned int size, const char *name,
                    unsigned int *out_lba, unsigned int *out_size)
{
    unsigned char sec[SECTOR];
    int nlen = (int)strlen(name);
    for (unsigned int pos = 0; pos < size; pos += SECTOR) {
        if (img_read(img, (unsigned long long)(lba + pos / SECTOR) * SECTOR, sec, SECTOR) < 0)
            return -1;
        for (int i = 0; i < SECTOR;) {
            int rlen = sec[i];
            if (rlen == 0)
                break; /* rest of sector is padding */
            if (i + rlen > SECTOR || rlen < 34)
                break;
            int flen = sec[i + 32];
            const char *fname = (const char *)sec + i + 33;
            int cmp = flen;
            for (int k = 0; k < flen; k++)
                if (fname[k] == ';') { cmp = k; break; }
            if (cmp == nlen && strncasecmp(fname, name, nlen) == 0) {
                *out_lba = rd32(sec + i + 2);
                *out_size = rd32(sec + i + 10);
                return 0;
            }
            i += rlen;
        }
    }
    return -1;
}

int iso_read_info(const char *path, char id[16], SfoInfo *sfo)
{
    Img img;
    memset(sfo, 0, sizeof(*sfo));
    id[0] = '\0';

    if (img_open(&img, path) < 0) {
        img_close(&img);
        return -1;
    }

    unsigned char pvd[SECTOR];
    if (img_read(&img, 16ULL * SECTOR, pvd, SECTOR) < 0 || memcmp(pvd + 1, "CD001", 5) != 0) {
        img_close(&img);
        return -1;
    }

    /* Same place ARK reads the ID from: "ULUS-10013" at PVD offset 883. */
    char raw[11];
    memcpy(raw, pvd + 883, 10);
    raw[10] = '\0';
    if (raw[4] == '-') {
        memcpy(id, raw, 4);
        memcpy(id + 4, raw + 5, 5);
        id[9] = '\0';
        if (!rm_is_gameid(id)) id[0] = '\0';
    }

    unsigned int root_lba = rd32(pvd + 156 + 2), root_size = rd32(pvd + 156 + 10);
    unsigned int game_lba, game_size, sfo_lba, sfo_size;
    if (dir_find(&img, root_lba, root_size, "PSP_GAME", &game_lba, &game_size) == 0 &&
        dir_find(&img, game_lba, game_size, "PARAM.SFO", &sfo_lba, &sfo_size) == 0 &&
        sfo_size > 0 && sfo_size <= MAX_SFO) {
        unsigned char *buf = malloc(sfo_size);
        if (buf) {
            if (img_read(&img, (unsigned long long)sfo_lba * SECTOR, buf, sfo_size) == 0)
                sfo_parse(buf, sfo_size, sfo);
            free(buf);
        }
    }
    img_close(&img);

    if (!id[0] && rm_is_gameid(sfo->disc_id)) {
        memcpy(id, sfo->disc_id, 9);
        id[9] = '\0';
    }
    return id[0] ? 0 : -1;
}
