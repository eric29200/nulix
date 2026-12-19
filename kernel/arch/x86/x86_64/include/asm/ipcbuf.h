#ifndef _X86_IPCBUF_H_
#define _X86_IPCBUF_H_

#include <ipc/ipc.h>

/* does the C library set IPC_64 flag, to choose between old and new structures ? (only new ones on x86_64) */
#define IPC_HAS_OLD_VERSION		0

/*
 * Semaphores array data structure.
 */
struct semid_ds {
	struct ipc_perm		sem_perm;		/* permissions */
	time_t			sem_otime;		/* last semop time */
	unsigned long		__unused1;
	time_t			sem_ctime;		/* last change time */
	unsigned long		__unused2;
	unsigned long		sem_nsems;		/* number of semaphores in array */
	unsigned long		__unused[2];
};

#endif
