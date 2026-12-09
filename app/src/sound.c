/*
 * System navigation sounds, read from the firmware at run time.
 *
 * The XMB's sounds live in flash0:/vsh/resource/system_plugin.rco as VAG
 * (PS-ADPCM) clips labelled snd_cursor, snd_decide and snd_cancel. An RCO
 * ("PRF") file is a 0xA4-byte header, then a tree of entries; on flash0 the
 * tree (with the labels) is usually zlib-compressed, while sound data is
 * always stored raw at header.pSoundData. Layout as documented by RCOMage
 * (rcofile.h / rcoreader.c). Nothing here is copied into Remapper: if the
 * file is missing or in a form we don't understand, the app stays silent.
 */
#include <pspkernel.h>
#include <pspaudio.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <zlib.h>

#include "sound.h"
#include "version.h"

#define RCO_PATH     "flash0:/vsh/resource/system_plugin.rco"
#define RCO_SIG      0x46525000u        /* "\0PRF" little-endian */
#define RCO_HDR_SIZE 0xA4
#define RCO_ENTRY    40                 /* sizeof(RCOEntry) */
#define RCO_TABLE_SOUND 6
#define TREE_MAX     (4 * 1024 * 1024)
#define CLIP_MAX     (512 * 1024)

#define OUT_RATE     44100
#define CHUNK        512                /* samples per audio output */

#define MAX_CLIPS    16

static const char *const g_labels[SND_COUNT] = { "snd_cursor", "snd_decide", "snd_cancel", "snd_popup" };

/* Which clip each sound uses, by (part of) its name: the VAG names on 6.6x
 * (se2_cursor.aif, se3_normal_ok.aif, se4_cansel.aif - Sony's spelling,
 * se12_system_ok.aif - the system dialog sound, e.g. "Do you want to cancel
 * text entry?") or the RCO labels (snd_cursor...). */
static const char *const g_keys[SND_COUNT][3] = {
    { "cursor", NULL },
    { "normal_ok", "decide", NULL },
    { "cansel", "cancel", NULL },
    { "system_ok", NULL },
};

typedef struct { short *pcm; int len; char name[40]; } Clip;   /* mono, OUT_RATE */

/* Every clip found, and which one each sound uses. */
static Clip   g_pool[MAX_CLIPS];
static int    g_pool_count;
static int    g_slot[SND_COUNT] = { -1, -1, -1, -1 };
static SceUID g_thread = -1, g_sema = -1;
static volatile int g_req = -1, g_quit;
static char   g_log_path[96];

static int sound_thread(SceSize args, void *argp);

/* ---- log --------------------------------------------------------------- */

void app_log(const char *fmt, ...)
{
    if (!g_log_path[0]) return;
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(buf) - 2) n = sizeof(buf) - 2;
    buf[n++] = '\n';
    SceUID fd = sceIoOpen(g_log_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND, 0777);
    if (fd < 0) return;
    sceIoWrite(fd, buf, n);
    sceIoClose(fd);
}

/* ---- reading ----------------------------------------------------------- */

static unsigned le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }
static unsigned le16(const unsigned char *p) { return p[0] | p[1] << 8; }
static unsigned be32(const unsigned char *p) { return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static int read_at(SceUID fd, unsigned off, void *buf, unsigned len)
{
    if (sceIoLseek32(fd, off, PSP_SEEK_SET) != (int)off) return -1;
    return sceIoRead(fd, buf, len) == (int)len ? 0 : -1;
}

/* ---- VAG (PS-ADPCM) ---------------------------------------------------- */

static const int g_coef[5][2] = { { 0, 0 }, { 60, 0 }, { 115, -52 }, { 98, -55 }, { 122, -60 } };

/* Decode a VAG clip (with or without its 48-byte "VAGp" header) into mono
 * PCM at OUT_RATE. Returns 0 on success. */
static int vag_decode(const unsigned char *d, unsigned len, Clip *out)
{
    unsigned rate = OUT_RATE;
    if (len >= 48 && !memcmp(d, "VAGp", 4)) {
        unsigned r = be32(d + 16);
        if (r >= 4000 && r <= 96000) rate = r;
        d += 48;
        len -= 48;
    }
    int blocks = len / 16;
    if (blocks <= 0) return -1;
    short *raw = malloc(blocks * 28 * sizeof(short));
    if (!raw) return -1;

    int n = 0, s1 = 0, s2 = 0;
    for (int b = 0; b < blocks; b++) {
        const unsigned char *blk = d + b * 16;
        int pred = blk[0] >> 4, shift = blk[0] & 15, flags = blk[1];
        if (flags == 7) break;                    /* end marker, no data */
        if (pred > 4) pred = 0;
        for (int i = 0; i < 28; i++) {
            int nib = (blk[2 + i / 2] >> ((i & 1) * 4)) & 15;
            int s = (short)(nib << 12) >> shift;
            s += (s1 * g_coef[pred][0] + s2 * g_coef[pred][1] + 32) >> 6;
            if (s > 32767) s = 32767;
            if (s < -32768) s = -32768;
            raw[n++] = (short)s;
            s2 = s1;
            s1 = s;
        }
        if (flags & 1) break;                     /* last block */
    }
    if (n == 0) { free(raw); return -1; }

    if (rate == OUT_RATE) {
        out->pcm = raw;
        out->len = n;
        return 0;
    }
    /* Linear resample to OUT_RATE. */
    int m = (int)((long long)n * OUT_RATE / rate);
    short *pcm = malloc((m + 1) * sizeof(short));
    if (!pcm) { free(raw); return -1; }
    for (int i = 0; i < m; i++) {
        long long pos = (long long)i * rate * 256 / OUT_RATE;    /* 8-bit fraction */
        int k = (int)(pos >> 8), f = (int)(pos & 255);
        int a = raw[k], b2 = k + 1 < n ? raw[k + 1] : a;
        pcm[i] = (short)(a + (b2 - a) * f / 256);
    }
    free(raw);
    out->pcm = pcm;
    out->len = m;
    return 0;
}

/*
 * The clips are stored at different, quiet levels. Bring every clip to the
 * same loudness: the RMS of its loudest LOUD_WIN samples (~46 ms, so long
 * tails don't count) is set to TARGET_RMS. The few peaks that would clip are
 * softly limited instead. Gain is capped at 4x.
 */
#define TARGET_RMS 2550
#define LOUD_WIN   2048
#define GAIN_CAP   1024                                /* 4x, 8-bit fraction */
#define KNEE       24000

static int soft_limit(int v)
{
    int a = v < 0 ? -v : v;
    if (a <= KNEE) return v;
    /* Above the knee, approach full scale smoothly (tanh curve). */
    float x = (float)(a - KNEE) / (32767 - KNEE);
    int y = KNEE + (int)((32767 - KNEE) * tanhf(x));
    return v < 0 ? -y : y;
}

/* RMS of the loudest LOUD_WIN-sample window (or the whole clip if shorter). */
static int loudness(const Clip *c)
{
    int w = c->len < LOUD_WIN ? c->len : LOUD_WIN;
    long long sq = 0, best;
    for (int i = 0; i < w; i++) sq += (long long)c->pcm[i] * c->pcm[i];
    best = sq;
    for (int i = w; i < c->len; i++) {
        sq += (long long)c->pcm[i] * c->pcm[i] - (long long)c->pcm[i - w] * c->pcm[i - w];
        if (sq > best) best = sq;
    }
    return w ? (int)sqrtf((float)(best / w)) : 0;
}

/* Per-clip level relative to TARGET_RMS, in percent, matching how the XMB
 * balances them: the system dialog sound is fainter than navigation. */
static const struct { const char *key; int pct; } g_trim[] = {
    { "system_ok", 55 },
    { "cansel", 80 },
    { "cancel", 80 },
};

static int trim_pct(const char *name)
{
    for (unsigned i = 0; i < sizeof(g_trim) / sizeof(g_trim[0]); i++)
        if (strstr(name, g_trim[i].key)) return g_trim[i].pct;
    return 100;
}

static void normalize(void)
{
    for (int k = 0; k < g_pool_count; k++) {
        Clip *c = &g_pool[k];
        int loud = loudness(c);
        if (!loud) {
            app_log("sound: '%s' is silent", c->name);
            continue;
        }
        int gain = TARGET_RMS * trim_pct(c->name) / 100 * 256 / loud;   /* 8-bit fraction */
        if (gain > GAIN_CAP) gain = GAIN_CAP;
        app_log("sound: '%s' loudness %d, gain %d.%02d", c->name, loud, gain / 256, gain % 256 * 100 / 256);
        for (int i = 0; i < c->len; i++)
            c->pcm[i] = (short)soft_limit(c->pcm[i] * gain / 256);
    }
}

/* Add a decoded clip to the pool. Returns 0 on success. */
static int pool_add(const unsigned char *vag, unsigned len, const char *name)
{
    if (g_pool_count == MAX_CLIPS) return -1;
    Clip *c = &g_pool[g_pool_count];
    if (vag_decode(vag, len, c) != 0) return -1;
    snprintf(c->name, sizeof(c->name), "%s", name);
    g_pool_count++;
    return 0;
}

/* Point each sound at the first clip whose name contains one of its keys. */
static int assign_slots(void)
{
    int n = 0;
    for (int s = 0; s < SND_COUNT; s++) {
        for (int k = 0; k < g_pool_count && g_slot[s] < 0; k++)
            for (int j = 0; g_keys[s][j]; j++)
                if (strstr(g_pool[k].name, g_keys[s][j])) { g_slot[s] = k; break; }
        if (g_slot[s] >= 0) {
            app_log("sound: %s = '%s'", g_labels[s], g_pool[g_slot[s]].name);
            n++;
        } else {
            app_log("sound: %s not found", g_labels[s]);
        }
    }
    return n;
}

/* ---- RCO --------------------------------------------------------------- */

/* Read the entry tree (file offsets >= RCO_HDR_SIZE map to tree[off - 0xA4]). */
static unsigned char *load_tree(SceUID fd, const unsigned char *hdr, unsigned file_size, unsigned *tree_len)
{
    unsigned compr = le32(hdr + 12) >> 4;
    if (compr == 0) {
        /* Uncompressed: the tree runs up to the attached data. */
        unsigned end = le32(hdr + 64) + le32(hdr + 68);        /* labels end */
        if (end <= RCO_HDR_SIZE || end > file_size || end - RCO_HDR_SIZE > TREE_MAX) return NULL;
        unsigned len = end - RCO_HDR_SIZE;
        unsigned char *t = malloc(len);
        if (!t || read_at(fd, RCO_HDR_SIZE, t, len) < 0) { free(t); return NULL; }
        *tree_len = len;
        return t;
    }
    if (compr != 1) {
        app_log("sound: tree uses compression %u (only zlib is supported)", compr);
        return NULL;
    }
    unsigned char ci[12];
    if (read_at(fd, RCO_HDR_SIZE, ci, sizeof(ci)) < 0) return NULL;
    unsigned packed = le32(ci), unpacked = le32(ci + 4);
    if (!packed || !unpacked || packed > TREE_MAX || unpacked > TREE_MAX || RCO_HDR_SIZE + 12 + packed > file_size) {
        app_log("sound: bad tree sizes packed=%u unpacked=%u", packed, unpacked);
        return NULL;
    }
    unsigned char *p = malloc(packed), *t = malloc(unpacked);
    if (!p || !t || read_at(fd, RCO_HDR_SIZE + 12, p, packed) < 0) { free(p); free(t); return NULL; }
    uLongf out_len = unpacked;
    int zr = uncompress(t, &out_len, p, packed);
    free(p);
    if (zr != Z_OK && !(zr == Z_DATA_ERROR && out_len > 0)) {
        app_log("sound: tree inflate failed (%d)", zr);
        free(t);
        return NULL;
    }
    *tree_len = (unsigned)out_len;
    return t;
}

/* Lower-case copy of a VAG header's 16-byte name field. */
static void vag_name(const unsigned char *h, char out[17])
{
    int k = 0;
    for (; k < 16 && h[32 + k]; k++) {
        char c = (char)h[32 + k];
        out[k] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (c >= 32 && c < 127 ? c : '?');
    }
    out[k] = '\0';
}

/*
 * Without the tree (e.g. it's RLZ-compressed, which we can't unpack), find the
 * clips by scanning the raw sound data for "VAGp" headers; they carry their
 * own names, which assign_slots() matches.
 */
static int scan_sound_data(SceUID fd, const unsigned char *hdr, unsigned file_size)
{
    unsigned start = le32(hdr + 136), len = le32(hdr + 140);
    if (!len || start + len > file_size || len > TREE_MAX) {
        app_log("sound: no sound data to scan");
        return 0;
    }
    unsigned char *d = malloc(len);
    if (!d || read_at(fd, start, d, len) < 0) { free(d); return 0; }

    int loaded = 0, clips = 0;
    for (unsigned off = 0; off + 48 <= len; off += 16) {
        if (memcmp(d + off, "VAGp", 4) != 0) continue;
        unsigned size = be32(d + off + 12);           /* data after the header */
        if (size > len - off - 48) size = len - off - 48;
        char name[17];
        vag_name(d + off, name);
        clips++;
        app_log("sound:  clip '%s' at +0x%X, %u bytes, %u Hz", name, off, size, be32(d + off + 16));
        if (pool_add(d + off, 48 + size, name) == 0) loaded++;
        off += (size / 16) * 16;                      /* skip the clip's data */
    }
    if (!clips)
        app_log("sound: no VAG headers in the sound data (first bytes %02X %02X %02X %02X)",
              d[0], d[1], d[2], d[3]);
    free(d);
    return loaded;
}

int sound_init(const char *log_dir)
{
    if (log_dir) {
        snprintf(g_log_path, sizeof(g_log_path), "%sapp_log.txt", log_dir);
        SceUID fd = sceIoOpen(g_log_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
        if (fd >= 0) sceIoClose(fd);
        app_log("Remapper " REMAPPER_VERSION);
    }

    SceUID fd = sceIoOpen(RCO_PATH, PSP_O_RDONLY, 0);
    if (fd < 0) {
        app_log("sound: can't open %s (%08X); no sounds", RCO_PATH, (unsigned)fd);
        return 0;
    }
    unsigned file_size = (unsigned)sceIoLseek32(fd, 0, PSP_SEEK_END);
    unsigned char hdr[RCO_HDR_SIZE];
    unsigned tree_len = 0;
    unsigned char *tree = NULL;
    int loaded = 0;

    if (read_at(fd, 0, hdr, sizeof(hdr)) < 0 || le32(hdr) != RCO_SIG) {
        app_log("sound: %s is not an RCO file", RCO_PATH);
        goto done;
    }
    app_log("sound: RCO version 0x%X, compression 0x%X, %u bytes", le32(hdr + 4), le32(hdr + 12), file_size);
    tree = load_tree(fd, hdr, file_size, &tree_len);
    if (!tree) {
        app_log("sound: no readable index; scanning the sound data instead");
        loaded = scan_sound_data(fd, hdr, file_size);
        goto done;
    }

    unsigned labels = le32(hdr + 64), labels_len = le32(hdr + 68);
    unsigned snd_data = le32(hdr + 136), snd_len = le32(hdr + 140);
#define TREE_OK(off, len) ((off) >= RCO_HDR_SIZE && (off) - RCO_HDR_SIZE + (len) <= tree_len)
    if (!TREE_OK(labels, labels_len) || snd_data + snd_len > file_size) {
        app_log("sound: labels or sound data out of range");
        goto done;
    }

    /* The sound table: header slot 28 per RCOMage; accept the neighbour too in
     * case the slots are swapped, by checking the entry type. */
    unsigned table = 0;
    for (int slot = 28; slot <= 32 && !table; slot += 4) {
        unsigned t = le32(hdr + slot);
        if (t != 0xFFFFFFFFu && TREE_OK(t, RCO_ENTRY) && (tree[t - RCO_HDR_SIZE] & 0xFF) == RCO_TABLE_SOUND)
            table = t;
    }
    if (!table) {
        app_log("sound: no sound table");
        goto done;
    }
    const unsigned char *te = tree + (table - RCO_HDR_SIZE);
    unsigned count = le32(te + 16);
    app_log("sound: %u sounds", count);

    unsigned e = table + RCO_ENTRY;
    for (unsigned i = 0; i < count && i < 256 && TREE_OK(e, RCO_ENTRY + 12 + 16); i++) {
        const unsigned char *en = tree + (e - RCO_HDR_SIZE);
        unsigned lab = le32(en + 4), next = le32(en + 20);
        /* Label: NUL-terminated, inside the label block. */
        char nm[40] = "?";
        if (lab < labels_len) {
            const char *name = (const char *)tree + (labels - RCO_HDR_SIZE) + lab;
            unsigned k = 0;
            while (k < sizeof(nm) - 1 && lab + k < labels_len && name[k]) { nm[k] = name[k]; k++; }
            nm[k] = '\0';
        }
        const unsigned char *se = en + RCO_ENTRY;
        unsigned fmt = le16(se), ch = le16(se + 2), total = le32(se + 4), off = le32(se + 8);
        unsigned c0_len = le32(se + 12), c0_off = le32(se + 16);
        if (ch == 0 || !c0_len) { c0_len = total; c0_off = off; }
        app_log("sound:  %-24s format %u, %u ch, %u bytes at +0x%X", nm, fmt, ch, c0_len, c0_off);

        if (fmt != 1 || c0_len > CLIP_MAX || c0_off + c0_len > snd_len) {
            app_log("sound:   can't use it");
        } else {
            unsigned char *buf = malloc(c0_len);
            if (buf && read_at(fd, snd_data + c0_off, buf, c0_len) == 0 && pool_add(buf, c0_len, nm) == 0)
                loaded++;
            else
                app_log("sound:   decode failed");
            free(buf);
        }
        e = next ? e + next : e + RCO_ENTRY + 12 + 16;
    }
#undef TREE_OK

done:
    free(tree);
    sceIoClose(fd);
    normalize();
    int named = assign_slots();
    app_log("sound: %d clips, %d of %d navigation sounds found", loaded, named, SND_COUNT);
    if (!loaded) return 0;

    g_sema = sceKernelCreateSema("RemapperSnd", 0, 0, 1, NULL);
    g_thread = sceKernelCreateThread("RemapperSound", sound_thread, 0x12, 0x2000, PSP_THREAD_ATTR_USER, NULL);
    if (g_sema < 0 || g_thread < 0 || sceKernelStartThread(g_thread, 0, NULL) < 0) {
        app_log("sound: can't start the audio thread");
        return 0;
    }
    return named;
}

/* ---- playback ---------------------------------------------------------- */

static int sound_thread(SceSize args, void *argp)
{
    static short out[CHUNK * 2];
    int ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, CHUNK, PSP_AUDIO_FORMAT_STEREO);
    if (ch < 0) return sceKernelExitDeleteThread(0);

    while (!g_quit) {
        sceKernelWaitSema(g_sema, 1, NULL);
        int id;
        while (!g_quit && (id = g_req) >= 0) {
            g_req = -1;
            const Clip *c = &g_pool[id];
            for (int pos = 0; pos < c->len && g_req < 0 && !g_quit; pos += CHUNK) {
                for (int i = 0; i < CHUNK; i++) {
                    short v = pos + i < c->len ? c->pcm[pos + i] : 0;
                    out[2 * i] = out[2 * i + 1] = v;
                }
                sceAudioOutputPannedBlocking(ch, PSP_AUDIO_VOLUME_MAX, PSP_AUDIO_VOLUME_MAX, out);
            }
        }
    }
    sceAudioChRelease(ch);
    return sceKernelExitDeleteThread(0);
}

static void sound_play_clip(int i)
{
    if (g_thread < 0 || i < 0 || i >= g_pool_count) return;
    g_req = i;
    sceKernelSignalSema(g_sema, 1);
}

void sound_play(Sound s)
{
    if (s >= 0 && s < SND_COUNT) sound_play_clip(g_slot[s]);
}

void sound_shutdown(void)
{
    if (g_thread >= 0) {
        g_quit = 1;
        sceKernelSignalSema(g_sema, 1);
        sceKernelWaitThreadEnd(g_thread, NULL);
        g_thread = -1;
    }
    if (g_sema >= 0) { sceKernelDeleteSema(g_sema); g_sema = -1; }
    for (int i = 0; i < g_pool_count; i++) { free(g_pool[i].pcm); g_pool[i].pcm = NULL; }
    g_pool_count = 0;
}
