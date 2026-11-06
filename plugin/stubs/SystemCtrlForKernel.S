	.set noreorder

#include "pspimport.s"

# Import stubs for the ARK-4 SystemControl kernel library.
# NIDs taken from reference/ARK-4/libs/SystemCtrlForKernel/SystemCtrlForKernel.S.
# Only list what we actually call; every entry here becomes a hard import
# that must resolve at load time.

	IMPORT_START "SystemCtrlForKernel",0x00090000
	IMPORT_FUNC  "SystemCtrlForKernel",0x1090A2E1,sctrlHENGetVersion
	IMPORT_FUNC  "SystemCtrlForKernel",0x159AF5CC,sctrlHENFindFunction
	IMPORT_FUNC  "SystemCtrlForKernel",0x826668E9,sctrlHENPatchSyscall
	IMPORT_FUNC  "SystemCtrlForKernel",0x17691875,sctrlFlushCache
	IMPORT_FUNC  "SystemCtrlForKernel",0xFCE44FB8,sctrlGetInitPARAM
