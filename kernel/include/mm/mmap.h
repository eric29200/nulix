#ifndef _MMAP_H_
#define _MMAP_H_

#include <fs/fs.h>
#include <lib/list.h>
#include <stddef.h>

/*
 * Old mmap argument.
 */
struct mmap_arg_struct {
	uint32_t		addr;
	uint32_t		len;
	uint32_t		prot;
	uint32_t		flags;
	uint32_t		fd;
	uint32_t		offset;
};

#define VM_READ			0x01
#define VM_WRITE		0x02
#define VM_EXEC			0x04
#define VM_SHARED		0x08
#define VM_GROWSDOWN		0x0100
#define VM_GROWSUP		0x0200
#define VM_SHM			0x0400
#define VM_DENYWRITE		0x0800
#define VM_EXECUTABLE		0x1000
#define VM_LOCKED		0x2000

#define MAP_SHARED       	1
#define MAP_PRIVATE      	2
#define MAP_TYPE         	0xF
#define MAP_FIXED        	0x10
#define MAP_ANONYMOUS    	0x20
#define MAP_DENYWRITE		0x0800

#define MREMAP_MAYMOVE		1
#define MREMAP_FIXED		2

#define PROT_READ		0x1		/* page can be read */
#define PROT_WRITE		0x2		/* page can be written */
#define PROT_EXEC		0x4		/* page can be executed */
#define PROT_NONE		0x0		/* page can not be accessed */

#define MS_ASYNC		1
#define MS_INVALIDATE		2
#define MS_SYNC			4

void build_mmap_avl(struct mm_struct *mm);
void avl_insert_neighbours(struct vm_area *new_node, struct vm_area **ptree, struct vm_area **to_the_left, struct vm_area **to_the_right);
void avl_remove(struct vm_area *node_to_delete, struct vm_area **ptree);
void remove_shared_vma(struct vm_area *vma);
unsigned long do_mmap(struct file *filp, unsigned long addr, size_t length, int prot, int flags, off_t offset);
int do_munmap(unsigned long addr, size_t length);
void insert_shared_vma(struct vm_area *vma);
struct vm_area *find_vma(struct mm_struct *mm, unsigned long addr);
struct vm_area *find_vma_intersection(struct mm_struct *mm, unsigned long start, unsigned long end);
void vmtruncate(struct inode *inode, off_t offset);

long old_mmap(struct mmap_arg_struct *arg);
long sys_mmap2(unsigned long addr, size_t length, int prot, int flags, int fd, uint32_t pgoffset);
long sys_munmap(unsigned long addr, size_t length);
long sys_mremap(unsigned long old_address, size_t old_size, size_t new_size, int flags, unsigned long new_address);
long sys_madvise(unsigned long addr, size_t length, int advice);
long sys_mprotect(unsigned long addr, size_t len, int prot);
long sys_mincore(unsigned long addr, size_t len, unsigned char *vec);
unsigned long sys_brk(unsigned long brk);

#endif
