#ifndef APP_ARK_USER_H
#define APP_ARK_USER_H

/*
 * ARK user-mode imports the app needs (ARK-4 and ARK-5 export them under the same
 * NIDs). pspsdk doesn't provide them. Stubs are in ../stubs/user_stubs.S.
 */

/*
 * ARK-4's SE configuration, copied field for field from
 * ../reference/ARK-4/common/include/systemctrl_se.h (binary compatible with PRO's).
 * sctrlSEGetConfigEx copies it only if `size` matches ARK's sizeof exactly;
 * otherwise it copies nothing, so zero the struct first.
 *
 * ARK-5's struct (SEConfigARK in ../reference/psp-cfw-sdk/include/systemctrl_se.h)
 * is a different, still-changing layout (44 bytes as of Dec 2026, fields inserted
 * before noumd), so it is deliberately not mirrored: on ARK-5 nothing is copied.
 */
typedef struct {
    unsigned int   magic;
    short          iso_cache_size;
    short          iso_cache_num;
    unsigned char  iso_cache;
    unsigned char  iso_cache_partition;
    unsigned char  umdseek;
    unsigned char  umdspeed;
    unsigned char  cpubus_clock;
    unsigned char  disable_pause;
    unsigned char  hidedlc;
    unsigned char  umdregion;
    unsigned char  vshregion;
    unsigned char  usbdevice;
    unsigned char  usbcharge;
    unsigned char  hidemac;
    unsigned char  noanalog;
    unsigned char  qaflags;
    unsigned char  launcher_mode;
    unsigned char  hidepics;
    unsigned char  usbdevice_rdonly;
    unsigned char  skiplogos;
    unsigned char  noumd;            /* "Disable UMD Drive" */
    unsigned char  hibblock;
    unsigned char  oldplugin;
    unsigned char  msspeed;
    unsigned char  noled;
    unsigned char  wpa2;
    unsigned char  force_high_memory;
    unsigned char  custom_update;
} ArkSEConfig;

/* ARK's sizeof(SEConfig): 4 + 2 + 2 + 26 bytes, padded to 4. */
_Static_assert(sizeof(ArkSEConfig) == 36, "ArkSEConfig must match ARK-4's SEConfig");

/* SystemCtrlForUser 0x8E426F09. The return value differs (ARK-4: a kernel pointer,
 * ARK-5: 0) and means nothing to us: check the copied magic instead. */
int sctrlSEGetConfigEx(ArkSEConfig *config, int size);

/* SystemCtrlForUser 0x159AF5CC: address of a function exported by a loaded
 * module (kernel ones included), 0 if not found. */
unsigned int sctrlHENFindFunction(const char *module, const char *library, unsigned int nid);

/* KUBridge 0x9060F69D: call a kernel-mode function with k1 = 0. Arguments in,
 * results out; returns < 0 on error. Layout from ARK's kubridge.h. */
typedef struct {
    unsigned int arg[12];
    unsigned int ret1, ret2;
} KernelCallArg;
int kuKernelCall(void *func, KernelCallArg *args);

#endif
