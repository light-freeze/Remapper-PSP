#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspsysmem_kernel.h>
#include <string.h>

#include "config.h"
#include "kfmt.h"
#include "log.h"

static char g_dir[48] = "ms0:" RM_DIR;

void config_init(const char *plugin_path)
{
    /* PSP Go users may keep plugins on internal storage (ef0:). */
    if (plugin_path && (plugin_path[0] == 'e' || plugin_path[0] == 'E') &&
        (plugin_path[1] == 'f' || plugin_path[1] == 'F'))
        k_snprintf(g_dir, sizeof(g_dir), "ef0:%s", RM_DIR);
}

const char *config_dir(void)
{
    return g_dir;
}

#define MAX_FILE (16 * 1024)

/* Read a whole small file into a heap buffer. Caller frees with free_file(). */
static char *read_file(const char *path, int *out_len, SceUID *out_block)
{
    *out_len = 0;
    *out_block = -1;

    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0)
        return NULL;

    int size = (int)sceIoLseek32(fd, 0, PSP_SEEK_END);
    sceIoLseek32(fd, 0, PSP_SEEK_SET);
    if (size <= 0 || size > MAX_FILE) {
        sceIoClose(fd);
        return NULL;
    }

    /* Kernel partition, released right after parsing. */
    SceUID block = sceKernelAllocPartitionMemory(1, "RemapperCfg", PSP_SMEM_Low, size + 1, NULL);
    if (block < 0) {
        sceIoClose(fd);
        return NULL;
    }
    char *buf = sceKernelGetBlockHeadAddr(block);
    int n = sceIoRead(fd, buf, size);
    sceIoClose(fd);
    if (n < 0) {
        sceKernelFreePartitionMemory(block);
        return NULL;
    }
    buf[n] = '\0';
    *out_len = n;
    *out_block = block;
    return buf;
}

int config_load_for_title(const char *key, char name[RM_NAME_MAX], RmProfile *profile)
{
    char path[RM_PATH_MAX], dir[RM_KEY_MAX];
    int len;
    SceUID block;

    k_snprintf(path, sizeof(path), "%s%s", g_dir, RM_TITLES_FILE);
    char *text = read_file(path, &len, &block);
    if (!text) {
        log_printf("No %s", path);
        return 0;
    }
    int found = rm_titles_find(text, len, key, name, RM_NAME_MAX);
    sceKernelFreePartitionMemory(block);
    if (!found)
        return 0;

    /* profiles/<title folder>/<name>.txt; older configs used profiles/<name>.txt. */
    rm_key_dirname(key, dir, sizeof(dir));
    k_snprintf(path, sizeof(path), "%s%s%s/%s%s", g_dir, RM_PROFILES_DIR, dir, name, RM_PROFILE_EXT);
    text = read_file(path, &len, &block);
    if (!text) {
        k_snprintf(path, sizeof(path), "%s%s%s%s", g_dir, RM_PROFILES_DIR, name, RM_PROFILE_EXT);
        text = read_file(path, &len, &block);
    }
    if (!text) {
        log_printf("Assigned profile missing: %s", path);
        return -1;
    }
    int rules = rm_profile_parse(profile, text, len);
    sceKernelFreePartitionMemory(block);
    log_printf("Loaded %s (%d rules)", path, rules);
    return 1;
}
