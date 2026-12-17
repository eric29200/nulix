#ifndef _STATFS_H_
#define _STATFS_H_

#include <stddef.h>

/*
 * File systems statistics.
 */
struct statfs64 {
	unsigned long	f_type;
	unsigned long	f_bsize;
	uint64_t	f_blocks;
	uint64_t	f_bfree;
	uint64_t	f_bavail;
	uint64_t	f_files;
	uint64_t	f_ffree;
	uint64_t	f_fsid;
	unsigned long	f_namelen;
	unsigned long	f_frsize;
	unsigned long	f_flags;
	unsigned long	f_spare[4];
};

#endif
