#ifndef _STDIO_H_
#define _STDIO_H_

#include <stdarg.h>
#include <stddef.h>

#define KERN_INFO		"5"

int sprintf(char *s, const char *format, ...);
int snprintf(char *s, size_t len, const char *format, ...);
int vsnprintf(char *buf, int n, const char *fmt, va_list ap);
int vsprintf(char *buf, const char *fmt, va_list ap);
int vprintf(const char *fmt, va_list ap);
int printk(const char *format, ...);
void panic(const char *format, ...);
long sys_syslog(int type, char *buf, int len);

unsigned long simple_strtoul(const char *cp, char **endp, unsigned int base);
long simple_strtol(const char *cp,char **endp, unsigned int base);

#endif
