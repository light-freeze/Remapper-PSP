#ifndef REMAPPER_KFMT_H
#define REMAPPER_KFMT_H

#include <stdarg.h>
#include <stddef.h>

/*
 * Bounded string formatting for kernel mode, built on SysclibForKernel's
 * prnt(). We don't link newlib into the kernel PRX, so use these instead of
 * snprintf/vsnprintf. Output is always NUL-terminated (if size > 0) and
 * truncated to fit. Returns the number of characters written (excluding NUL).
 */
int k_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int k_snprintf(char *buf, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

#endif
