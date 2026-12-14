#include <sys/syscall.h>
#include <proc/sched.h>
#include <proc/ptrace.h>
#include <fs/fs.h>
#include <net/socket.h>
#include <mm/swap.h>
#include <ipc/ipc.h>
#include <sys/sys.h>
#include <x86/tls.h>
#include <x86/ldt.h>
#include <stdio.h>
#include <stderr.h>

/* system calls table */
static const void *syscalls[] = {
	[__NR_exit]			= sys_exit,
	[__NR_fork]			= sys_fork,
	[__NR_vfork]			= sys_vfork,
	[__NR_read]			= sys_read,
	[__NR_write]			= sys_write,
	[__NR_open]			= sys_open,
	[__NR_close]			= sys_close,
	[__NR_execve]			= sys_execve,
	[__NR_brk]			= sys_brk,
	[__NR_dup]			= sys_dup,
	[__NR_dup2]			= sys_dup2,
	[__NR_getppid]			= sys_getppid,
	[__NR_waitpid]			= sys_waitpid,
	[__NR_access]			= sys_access,
	[__NR_chdir]			= sys_chdir,
	[__NR_mkdir]			= sys_mkdir,
	[__NR_lseek]			= sys_lseek,
	[__NR_getpid]			= sys_getpid,
	[__NR_creat]			= sys_creat,
	[__NR_link]			= sys_link,
	[__NR_unlink]			= sys_unlink,
	[__NR_rmdir]			= sys_rmdir,
	[__NR_wait4]			= sys_wait4,
	[__NR_readv]			= sys_readv,
	[__NR_writev]			= sys_writev,
	[__NR_nanosleep]		= sys_nanosleep,
	[__NR_getdents64]		= sys_getdents64,
	[__NR_getpgid]			= sys_getpgid,
	[__NR_setpgid]			= sys_setpgid,
	[__NR_rt_sigaction]		= sys_rt_sigaction,
	[__NR_kill]			= sys_kill,
	[__NR_rt_sigprocmask]	 	= sys_rt_sigprocmask,
	[__NR_sigreturn]		= sys_sigreturn,
	[__NR_getuid]			= sys_getuid,
	[__NR_geteuid]			= sys_geteuid,
	[__NR_setuid]			= sys_setuid,
	[__NR_getgid]			= sys_getgid,
	[__NR_getegid]			= sys_getegid,
	[__NR_setgid]			= sys_setgid,
	[__NR_getuid32]			= sys_getuid,
	[__NR_geteuid32]		= sys_geteuid,
	[__NR_setuid32]			= sys_setuid,
	[__NR_getgid32]			= sys_getgid,
	[__NR_getegid32]		= sys_getegid,
	[__NR_setgid32]			= sys_setgid,
	[__NR_getcwd]			= sys_getcwd,
	[__NR_ioctl]			= sys_ioctl,
	[__NR_fcntl]			= sys_fcntl,
	[__NR_fcntl64]			= sys_fcntl,
	[__NR_statx]			= sys_statx,
	[__NR_umask]			= sys_umask,
	[__NR_mmap]			= old_mmap,
	[__NR_mmap2]			= sys_mmap2,
	[__NR_munmap]			= sys_munmap,
	[__NR_mremap]			= sys_mremap,
	[__NR_gettid]			= sys_gettid,
	[__NR_get_thread_area]		= sys_get_thread_area,
	[__NR_set_thread_area]		= sys_set_thread_area,
	[__NR_exit_group]		= sys_exit_group,
	[__NR_set_tid_address]		= sys_set_tid_address,
	[__NR_faccessat]		= sys_faccessat,
	[__NR_faccessat2]		= sys_faccessat2,
	[__NR_mkdirat]			= sys_mkdirat,
	[__NR_linkat]			= sys_linkat,
	[__NR_unlinkat]			= sys_unlinkat,
	[__NR_openat]			= sys_openat,
	[__NR_symlink]			= sys_symlink,
	[__NR_symlinkat]		= sys_symlinkat,
	[__NR_readlink]			= sys_readlink,
	[__NR_readlinkat]		= sys_readlinkat,
	[__NR_uname]			= sys_uname,
	[__NR_pipe]			= sys_pipe,
	[__NR_pipe2]			= sys_pipe2,
	[__NR_clock_gettime64]		= sys_clock_gettime64,
	[__NR_clock_gettime32]		= sys_clock_gettime32,
	[__NR_sysinfo]			= sys_sysinfo,
	[__NR_rename]			= sys_rename,
	[__NR_renameat]			= sys_renameat,
	[__NR_renameat2]		= sys_renameat2,
	[__NR_socket]			= sys_socket,
	[__NR_sendto]			= sys_sendto,
	[__NR_sendmsg]			= sys_sendmsg,
	[__NR_recvmsg]			= sys_recvmsg,
	[__NR_poll]			= sys_poll,
	[__NR_bind]			= sys_bind,
	[__NR_recvfrom]			= sys_recvfrom,
	[__NR_setitimer]		= sys_setitimer,
	[__NR_connect]			= sys_connect,
	[__NR_llseek]			= sys_llseek,
	[__NR_chmod]			= sys_chmod,
	[__NR_listen]			= sys_listen,
	[__NR_select]			= sys_select,
	[__NR_accept]			= sys_accept,
	[__NR_mknod]			= sys_mknod,
	[__NR_getsockname]		= sys_getsockname,
	[__NR_getpeername]		= sys_getpeername,
	[__NR_chown32]			= sys_chown,
	[__NR_lchown32]			= sys_lchown,
	[__NR_fchown32]			= sys_fchown,
	[__NR_fchmod]			= sys_fchmod,
	[__NR_setgroups32]		= sys_setgroups,
	[__NR_truncate64]		= sys_truncate64,
	[__NR_ftruncate64]		= sys_ftruncate64,
	[__NR_utimensat]		= sys_utimensat,
	[__NR_sync]			= sys_sync,
	[__NR_chroot]			= sys_chroot,
	[__NR_reboot]			= sys_reboot,
	[__NR_mount]			= sys_mount,
	[__NR_umount2]			= sys_umount2,
	[__NR_statfs64]			= sys_statfs64,
	[__NR_fstatfs64]		= sys_fstatfs64,
	[__NR_pselect6]			= sys_pselect6,
	[__NR_fchmodat]			= sys_fchmodat,
	[__NR_fchownat]			= sys_fchownat,
	[__NR_stat64]			= sys_stat64,
	[__NR_lstat64]			= sys_lstat64,
	[__NR_fstat64]			= sys_fstat64,
	[__NR_fstatat64]		= sys_fstatat64,
	[__NR_fsync]			= sys_fsync,
	[__NR_fchdir]			= sys_fchdir,
	[__NR_madvise]			= sys_madvise,
	[__NR_clone]			= sys_clone,
	[__NR_getrandom]		= sys_getrandom,
	[__NR_mprotect]			= sys_mprotect,
	[__NR_pread64]			= sys_pread64,
	[__NR_pwrite64]			= sys_pwrite64,
	[__NR_getsid]			= sys_getsid,
	[__NR_setsid]			= sys_setsid,
	[__NR_getrusage]		= sys_getrusage,
	[__NR_pause]			= sys_pause,
	[__NR_getsockopt]		= sys_getsockopt,
	[__NR_setsockopt]		= sys_setsockopt,
	[__NR_prlimit64]		= sys_prlimit64,
	[__NR_fadvise64]		= sys_fadvise64,
	[__NR_shutdown]			= sys_shutdown,
	[__NR_setresuid]		= sys_setresuid,
	[__NR_setresgid]		= sys_setresgid,
	[__NR_rt_sigsuspend]		= sys_rt_sigsuspend,
	[__NR_tkill]			= sys_tkill,
	[__NR_socketcall]		= sys_socketcall,
	[__NR_rt_sigtimedwait]		= sys_rt_sigtimedwait,
	[__NR_sendfile64]		= sys_sendfile64,
	[__NR_syslog]			= sys_syslog,
	[__NR_rt_sigpending]		= sys_rt_sigpending,
	[__NR_mincore]			= sys_mincore,
	[__NR_getpriority]		= sys_getpriority,
	[__NR_setpriority]		= sys_setpriority,
	[__NR_modify_ldt]		= sys_modify_ldt,
	[__NR_sethostname]		= sys_sethostname,
	[__NR_prctl]			= sys_prctl,
	[__NR_getgroups32]		= sys_getgroups,
	[__NR_alarm]			= sys_alarm,
	[__NR_time]			= sys_time,
	[__NR_getpgrp]			= sys_getpgrp,
	[__NR_umount]			= sys_umount,
	[__NR_fdatasync]		= sys_fdatasync,
	[__NR_stat]			= sys_stat,
	[__NR_fstat]			= sys_fstat,
	[__NR_vhangup]			= sys_vhangup,
	[__NR_ptrace]			= sys_ptrace,
	[__NR_ipc]			= sys_ipc,
	[__NR_ppoll]			= sys_ppoll,
	[__NR_socketpair]		= sys_socketpair,
	[__NR_swapon]			= sys_swapon,
	[__NR_swapoff]			= sys_swapoff,
	[__NR_rt_sigreturn]		= sys_rt_sigreturn,
	[__NR_sigaltstack]		= sys_sigaltstack,
	[__NR_times]			= sys_times,
	[__NR_sched_yield]		= sys_sched_yield,
	[__NR_clock_getres64]		= sys_clock_getres64,
	[__NR_clock_getres32]		= sys_clock_getres32,
	[__NR_clock_nanosleep64]	= sys_clock_nanosleep64,
	[__NR_clock_nanosleep32]	= sys_clock_nanosleep32,
	[__NR_getitimer]		= sys_getitimer,
};

/*
 * System call dispatcher.
 */
static void syscall_handler(struct registers *regs)
{
	unsigned long syscall_nr = regs->eax;
	int ret;

	/* save system call number */
	regs->orig_eax = syscall_nr;

	/* system calls are interruptible (exception_handler() disables interrupts again on return) */
	irq_enable();

	/* system call not handled */
	if (syscall_nr >= sizeof(syscalls) / sizeof(syscalls[0]) || syscalls[syscall_nr] == NULL) {
		regs->eax = -ENOSYS;
		printk("Unknown system call : %d (process %d @ 0x%x)\n", syscall_nr, current->pid, regs->eip);
		return;
	}

	/* trace system call */
	if (current->ptrace & PT_TRACESYS)
		syscall_trace();

	/* save current registers */
	memcpy(&current->thread.regs, regs, sizeof(struct registers));

	/* execute system call */
	ret = ((syscall_f) syscalls[syscall_nr])(regs->ebx, regs->ecx, regs->edx, regs->esi, regs->edi, regs->ebp);

	/* restore registers and set return value */
	memcpy(regs, &current->thread.regs, sizeof(struct registers));
	regs->eax = ret;
}

/*
 * Init system calls.
 */
void init_syscall()
{
	register_exception_handler(0x80, syscall_handler);
}
