#include <sys/syscall.h>
#include <proc/sched.h>
#include <proc/ptrace.h>
#include <fs/fs.h>
#include <net/socket.h>
#include <mm/swap.h>
#include <ipc/ipc.h>
#include <ipc/msg.h>
#include <ipc/sem.h>
#include <ipc/shm.h>
#include <sys/sys.h>
#include <stdio.h>
#include <stderr.h>
#include <asm/interrupt.h>
#include <asm/process.h>
#include <asm/uaccess.h>
#include <asm/gdt.h>
#include <asm/msr.h>

/* flags cleared at system call entry : alignment check, nested task, I/O privilege level, direction, interrupts, trap */
#define SYSCALL_FLAGS_MASK		0x47700

/* system calls entry point (defined in arch/x86/x86_64/setup.S) */
extern void syscall_entry();

/*
 * Memory map system call (offset is in bytes).
 */
static long sys_mmap(unsigned long addr, size_t length, int prot, int flags, int fd, unsigned long offset)
{
	if (offset & ~PAGE_MASK)
		return -EINVAL;

	return sys_mmap2(addr, length, prot, flags, fd, offset >> PAGE_SHIFT);
}

/*
 * Statfs system call.
 */
static long sys_statfs(const char *path, struct statfs64 *buf)
{
	return sys_statfs64(path, sizeof(struct statfs64), buf);
}

/*
 * Fstatfs system call.
 */
static long sys_fstatfs(int fd, struct statfs64 *buf)
{
	return sys_fstatfs64(fd, sizeof(struct statfs64), buf);
}

/*
 * Attach a shared memory segment system call (returns the address).
 */
static long sys_shmat64(int shmid, char *shmaddr, int shmflg)
{
	unsigned long addr;
	long ret;

	ret = sys_shmat(shmid, shmaddr, shmflg, &addr);

	return ret ? ret : (long) addr;
}

/*
 * Semaphore control system call (union semun is given by value).
 */
static long sys_semctl64(int semid, int semnum, int cmd, unsigned long arg)
{
	if (cmd == IPC_INFO || cmd == SEM_INFO)
		return sys_semctl(semid, semnum, cmd, (void *) arg);

	return sys_semctl(semid, semnum, cmd, &arg);
}

/*
 * Get time system call.
 */
static long sys_gettimeofday(struct old_timeval *utv, void *tz)
{
	struct kernel_timeval now;
	struct old_timeval ktv;

	UNUSED(tz);

	/* get current time */
	get_xtimes(&now);
	ktv.tv_sec = startup_time + now.tv_sec;
	ktv.tv_usec = now.tv_nsec / 1000L;

	/* copy to user space */
	if (utv && copy_to_user(utv, &ktv, sizeof(struct old_timeval)))
		return -EFAULT;

	return 0;
}

/* system calls table */
const void *syscalls[] = {
	[__NR_read]			= sys_read,
	[__NR_write]			= sys_write,
	[__NR_open]			= sys_open,
	[__NR_close]			= sys_close,
	[__NR_stat]			= sys_stat64,
	[__NR_fstat]			= sys_fstat64,
	[__NR_lstat]			= sys_lstat64,
	[__NR_poll]			= sys_poll,
	[__NR_lseek]			= sys_lseek,
	[__NR_mmap]			= sys_mmap,
	[__NR_mprotect]			= sys_mprotect,
	[__NR_munmap]			= sys_munmap,
	[__NR_brk]			= sys_brk,
	[__NR_rt_sigaction]		= sys_rt_sigaction,
	[__NR_rt_sigprocmask]		= sys_rt_sigprocmask,
	[__NR_rt_sigreturn]		= sys_rt_sigreturn,
	[__NR_ioctl]			= sys_ioctl,
	[__NR_pread64]			= sys_pread64,
	[__NR_pwrite64]			= sys_pwrite64,
	[__NR_readv]			= sys_readv,
	[__NR_writev]			= sys_writev,
	[__NR_access]			= sys_access,
	[__NR_pipe]			= sys_pipe,
	[__NR_select]			= sys_select,
	[__NR_sched_yield]		= sys_sched_yield,
	[__NR_mremap]			= sys_mremap,
	[__NR_mincore]			= sys_mincore,
	[__NR_madvise]			= sys_madvise,
	[__NR_shmget]			= sys_shmget,
	[__NR_shmat]			= sys_shmat64,
	[__NR_shmctl]			= sys_shmctl,
	[__NR_dup]			= sys_dup,
	[__NR_dup2]			= sys_dup2,
	[__NR_pause]			= sys_pause,
	[__NR_nanosleep]		= sys_nanosleep,
	[__NR_getitimer]		= sys_getitimer,
	[__NR_alarm]			= sys_alarm,
	[__NR_setitimer]		= sys_setitimer,
	[__NR_getpid]			= sys_getpid,
	[__NR_sendfile]			= sys_sendfile64,
	[__NR_socket]			= sys_socket,
	[__NR_connect]			= sys_connect,
	[__NR_accept]			= sys_accept,
	[__NR_sendto]			= sys_sendto,
	[__NR_recvfrom]			= sys_recvfrom,
	[__NR_sendmsg]			= sys_sendmsg,
	[__NR_recvmsg]			= sys_recvmsg,
	[__NR_shutdown]			= sys_shutdown,
	[__NR_bind]			= sys_bind,
	[__NR_listen]			= sys_listen,
	[__NR_getsockname]		= sys_getsockname,
	[__NR_getpeername]		= sys_getpeername,
	[__NR_socketpair]		= sys_socketpair,
	[__NR_setsockopt]		= sys_setsockopt,
	[__NR_getsockopt]		= sys_getsockopt,
	[__NR_clone]			= sys_clone,
	[__NR_fork]			= sys_fork,
	[__NR_vfork]			= sys_vfork,
	[__NR_execve]			= sys_execve,
	[__NR_exit]			= sys_exit,
	[__NR_wait4]			= sys_wait4,
	[__NR_kill]			= sys_kill,
	[__NR_uname]			= sys_uname,
	[__NR_semget]			= sys_semget,
	[__NR_semop]			= sys_semop,
	[__NR_semctl]			= sys_semctl64,
	[__NR_shmdt]			= sys_shmdt,
	[__NR_msgget]			= sys_msgget,
	[__NR_msgsnd]			= sys_msgsnd,
	[__NR_msgrcv]			= sys_msgrcv,
	[__NR_msgctl]			= sys_msgctl,
	[__NR_fcntl]			= sys_fcntl,
	[__NR_fsync]			= sys_fsync,
	[__NR_fdatasync]		= sys_fdatasync,
	[__NR_truncate]			= sys_truncate64,
	[__NR_ftruncate]		= sys_ftruncate64,
	[__NR_getcwd]			= sys_getcwd,
	[__NR_chdir]			= sys_chdir,
	[__NR_fchdir]			= sys_fchdir,
	[__NR_rename]			= sys_rename,
	[__NR_mkdir]			= sys_mkdir,
	[__NR_rmdir]			= sys_rmdir,
	[__NR_creat]			= sys_creat,
	[__NR_link]			= sys_link,
	[__NR_unlink]			= sys_unlink,
	[__NR_symlink]			= sys_symlink,
	[__NR_readlink]			= sys_readlink,
	[__NR_chmod]			= sys_chmod,
	[__NR_fchmod]			= sys_fchmod,
	[__NR_chown]			= sys_chown,
	[__NR_fchown]			= sys_fchown,
	[__NR_lchown]			= sys_lchown,
	[__NR_umask]			= sys_umask,
	[__NR_gettimeofday]		= sys_gettimeofday,
	[__NR_getrusage]		= sys_getrusage,
	[__NR_sysinfo]			= sys_sysinfo,
	[__NR_times]			= sys_times,
	[__NR_ptrace]			= sys_ptrace,
	[__NR_getuid]			= sys_getuid,
	[__NR_syslog]			= sys_syslog,
	[__NR_getgid]			= sys_getgid,
	[__NR_setuid]			= sys_setuid,
	[__NR_setgid]			= sys_setgid,
	[__NR_geteuid]			= sys_geteuid,
	[__NR_getegid]			= sys_getegid,
	[__NR_setpgid]			= sys_setpgid,
	[__NR_getppid]			= sys_getppid,
	[__NR_getpgrp]			= sys_getpgrp,
	[__NR_setsid]			= sys_setsid,
	[__NR_getgroups]		= sys_getgroups,
	[__NR_setgroups]		= sys_setgroups,
	[__NR_setresuid]		= sys_setresuid,
	[__NR_setresgid]		= sys_setresgid,
	[__NR_getpgid]			= sys_getpgid,
	[__NR_getsid]			= sys_getsid,
	[__NR_rt_sigpending]		= sys_rt_sigpending,
	[__NR_rt_sigtimedwait]		= sys_rt_sigtimedwait,
	[__NR_rt_sigsuspend]		= sys_rt_sigsuspend,
	[__NR_sigaltstack]		= sys_sigaltstack,
	[__NR_mknod]			= sys_mknod,
	[__NR_statfs]			= sys_statfs,
	[__NR_fstatfs]			= sys_fstatfs,
	[__NR_getpriority]		= sys_getpriority,
	[__NR_setpriority]		= sys_setpriority,
	[__NR_vhangup]			= sys_vhangup,
	[__NR_prctl]			= sys_prctl,
	[__NR_arch_prctl]		= sys_arch_prctl,
	[__NR_chroot]			= sys_chroot,
	[__NR_sync]			= sys_sync,
	[__NR_mount]			= sys_mount,
	[__NR_umount2]			= sys_umount2,
	[__NR_swapon]			= sys_swapon,
	[__NR_swapoff]			= sys_swapoff,
	[__NR_reboot]			= sys_reboot,
	[__NR_sethostname]		= sys_sethostname,
	[__NR_gettid]			= sys_gettid,
	[__NR_tkill]			= sys_tkill,
	[__NR_time]			= sys_time,
	[__NR_getdents64]		= sys_getdents64,
	[__NR_set_tid_address]		= sys_set_tid_address,
	[__NR_fadvise64]		= sys_fadvise64,
	[__NR_clock_gettime]		= sys_clock_gettime64,
	[__NR_clock_getres]		= sys_clock_getres64,
	[__NR_clock_nanosleep]		= sys_clock_nanosleep64,
	[__NR_exit_group]		= sys_exit_group,
	[__NR_openat]			= sys_openat,
	[__NR_mkdirat]			= sys_mkdirat,
	[__NR_fchownat]			= sys_fchownat,
	[__NR_newfstatat]		= sys_fstatat64,
	[__NR_unlinkat]			= sys_unlinkat,
	[__NR_renameat]			= sys_renameat,
	[__NR_linkat]			= sys_linkat,
	[__NR_symlinkat]		= sys_symlinkat,
	[__NR_readlinkat]		= sys_readlinkat,
	[__NR_fchmodat]			= sys_fchmodat,
	[__NR_faccessat]		= sys_faccessat,
	[__NR_pselect6]			= sys_pselect6,
	[__NR_ppoll]			= sys_ppoll,
	[__NR_utimensat]		= sys_utimensat,
	[__NR_pipe2]			= sys_pipe2,
	[__NR_prlimit64]		= sys_prlimit64,
	[__NR_renameat2]		= sys_renameat2,
	[__NR_getrandom]		= sys_getrandom,
	[__NR_statx]			= sys_statx,
	[__NR_faccessat2]		= sys_faccessat2,
};

/* number of system calls */
const size_t nr_syscalls = sizeof(syscalls) / sizeof(syscalls[0]);

/*
 * Init system calls.
 */
void init_syscall()
{
	/* syscall_entry() builds a 0x80 exception */
	register_exception_handler(0x80, syscall_handler);

	/* kernel code segment (data segment is the next one), and user segments for sysret (not used) */
	wrmsr(MSR_STAR, ((uint64_t) KERNEL_CSEG << 32) | ((uint64_t) (KERNEL_DSEG | DPL_USER) << 48));
	wrmsr(MSR_LSTAR, (unsigned long) syscall_entry);
	wrmsr(MSR_SFMASK, SYSCALL_FLAGS_MASK);
	wrmsr(MSR_EFER, rdmsr(MSR_EFER) | EFER_SCE);
}
