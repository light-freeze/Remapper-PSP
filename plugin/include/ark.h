/*
 * Minimal declarations for the ARK-4 SystemControl functions we import.
 * Signatures mirror reference/ARK-4/common/include/systemctrl.h.
 * Keep in sync with stubs/SystemCtrlForKernel.S.
 */
#ifndef REMAPPER_ARK_H
#define REMAPPER_ARK_H

#include <psptypes.h>

int          sctrlHENGetVersion(void);
unsigned int sctrlHENFindFunction(char *modname, char *libname, unsigned int nid);
void         sctrlHENPatchSyscall(void *addr, void *newaddr);
void         sctrlFlushCache(void);
int          sctrlGetInitPARAM(const char *paramName, u16 *paramType, u32 *paramLength, void *paramBuffer);

#endif
