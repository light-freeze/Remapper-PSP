	.set noreorder

#include "pspimport.s"

# User-mode imports pspsdk doesn't provide. Declared in ../src/ark_user.h.
# If one doesn't resolve (not running on ARK-4), calling it returns an error
# instead of crashing; the app treats that as "unknown" and carries on.

# NID from ../reference/ARK-4/libs/SystemCtrlForUser/SystemCtrlForUser.S.
	IMPORT_START "SystemCtrlForUser",0x40090000
	IMPORT_FUNC  "SystemCtrlForUser",0x8E426F09,sctrlSEGetConfigEx
	IMPORT_FUNC  "SystemCtrlForUser",0x159AF5CC,sctrlHENFindFunction

# NID from ../reference/ARK-4/libs/KUBridge/KUBridge.S (ARK-5: same, SHA-1 of the name).
	IMPORT_START "KUBridge",0x40090000
	IMPORT_FUNC  "KUBridge",0x9060F69D,kuKernelCall

