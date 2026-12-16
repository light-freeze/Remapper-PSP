#ifndef REMAPPER_NOTICE_H
#define REMAPPER_NOTICE_H

/* Hook sceDisplaySetFrameBuf so notices can be drawn. Returns 1 if hooked. */
int  notice_install(void);
/* Put the syscall back (only if it still points at our hook). */
void notice_uninstall(void);
/* Show `text` (must stay valid) top-left for 3 s. Safe from any context, with
 * or without notice_install: it only sets two variables. */
void notice_show(const char *text);
/* Frames the notice was drawn on so far (for the log). */
unsigned int notice_frames(void);

#endif
