#ifndef _STAT_H_
#define _STAT_H_

#include <asm/stat.h>
#include <stddef.h>

#define STATX_BASIC_STATS	0x000007FFU

/*
 * Statx timestamp structure.
 */
struct statx_timestamp {
	int64_t		tv_sec;
	uint32_t	tv_nsec;
	int32_t		pad;
};

/*
 * Statx file structure.
 */
struct statx {
	uint32_t			stx_mask;
	uint32_t			stx_blksize;
	uint64_t			stx_attributes;
	uint32_t			stx_nlink;
	uint32_t			stx_uid;
	uint32_t			stx_gid;
	uint16_t			stx_mode;
	uint16_t			__spare0;
	uint64_t			stx_ino;
	uint64_t			stx_size;
	uint64_t			stx_blocks;
	uint64_t			stx_attributes_mask;
	struct statx_timestamp		stx_atime;
	struct statx_timestamp		stx_btime;
	struct statx_timestamp		stx_ctime;
	struct statx_timestamp		stx_mtime;
	uint32_t			stx_rdev_major;
	uint32_t			stx_rdev_minor;
	uint32_t			stx_dev_major;
	uint32_t			stx_dev_minor;
	uint64_t			__spare1;
};

/*
 * Old stat file structure.
 */
struct old_stat {
	unsigned short			st_dev;
	unsigned short			st_ino;
	unsigned short			st_mode;
	unsigned short			st_nlink;
	unsigned short			st_uid;
	unsigned short			st_gid;
	unsigned short			st_rdev;
	unsigned long			st_size;
	unsigned long			st_atime;
	unsigned long			st_mtime;
	unsigned long			st_ctime;
};

#endif
