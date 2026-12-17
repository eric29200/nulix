#ifndef _SYS_H_
#define _SYS_H_

#include <stddef.h>
#include <time.h>
#include <resource.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>

long sys_clock_gettime64(clockid_t clockid, struct timespec *tp);
long sys_clock_gettime32(clockid_t clockid, struct old_timespec *tp);
long sys_clock_getres64(clockid_t clockid, struct timespec *tp);
long sys_clock_getres32(clockid_t clockid, struct old_timespec *tp);
int clock_get(clockid_t clockid, struct timespec *tp);
long sys_time(long *tloc);
long sys_times(struct tms *buf);
long sys_getrandom(void *buf, size_t buflen, unsigned int flags);
long sys_getrusage(int who, struct rusage *ru);
long sys_pause();
long sys_prlimit64(pid_t pid, int resource, struct rlimit64 *new_limit, struct rlimit64 *old_limit);
long sys_reboot(int magic1, int magic2, int cmd, void *arg);
long sys_sysinfo(struct sysinfo *uinfo);
void do_sysinfo(struct sysinfo *info);
mode_t sys_umask(mode_t mask);
long sys_uname(struct utsname *buf);
long sys_sethostname(const char *name, size_t len);
long sys_getpriority(int which, int who);
long sys_setpriority(int which, int who, int niceval);
long sys_prctl(int option, unsigned long arg2, unsigned long arg3, unsigned long arg4, unsigned long arg5);

#endif
