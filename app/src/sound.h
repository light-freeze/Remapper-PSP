#ifndef APP_SOUND_H
#define APP_SOUND_H

/* The system's own navigation sounds, as the XMB plays them. */
/* SND_POPUP (the system dialog sound): one of our own popups opens, or a
 * remap key was recorded. */
typedef enum { SND_CURSOR, SND_DECIDE, SND_CANCEL, SND_POPUP, SND_COUNT } Sound;

/*
 * Load the sounds from the firmware (flash0:/vsh/resource/system_plugin.rco)
 * and start the playback thread. Nothing is copied or bundled: if the file
 * can't be read, the app is simply silent. What was found is written to
 * <log_dir>app_log.txt. Returns the number of named sounds found.
 */
int  sound_init(const char *log_dir);
/* Play a sound now, cutting off whatever is playing. No-op if not loaded. */
void sound_play(Sound s);
void sound_shutdown(void);

/* Append a line to <log_dir>app_log.txt (opened by sound_init; no-op before that). */
void app_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
