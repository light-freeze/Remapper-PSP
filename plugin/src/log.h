#ifndef REMAPPER_LOG_H
#define REMAPPER_LOG_H

/* Truncate <dir>log.txt and log to it from now on. */
void log_init(const char *dir);

/* Append a printf-style line (opens/closes the file each call). Not for hook paths. */
void log_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
