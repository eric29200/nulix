#ifndef _MM_H_
#define _MM_H_

#include <lib/list.h>
#include <grub/multiboot2.h>
#include <sys/sys.h>
#include <stddef.h>

#define KCODE_START			0x00000000				/* kernel code : from 0 to 4 MB */
#define KCODE_END			0x00400000
#define UMAP_START			0x40000000				/* user memory map : from 1 GB to 3 GB */
#define UMAP_END			(PAGE_OFFSET)
#define KPAGE_START			(PAGE_OFFSET)				/* kernel pages : from 3 GB to 4 GB */
#define KPAGE_END			0xF0000000
#define USTACK_START			0xF8000000				/* user stack */
#define USTACK_LIMIT			(8 * 1024 * 1024)			/* user stack limit = 8 MB */

/*
 * Virtual memory area structure.
 */
struct vm_area {
	unsigned long			vm_start;
	unsigned long			vm_end;
	uint16_t			vm_flags;
	uint32_t			vm_page_prot;
	off_t				vm_offset;
	struct file *			vm_file;
	struct mm_struct *		vm_mm;
	struct vm_operations *		vm_ops;
	struct vm_area *		vm_next;
	int				vm_avl_height;
	struct vm_area *		vm_avl_left;
	struct vm_area *		vm_avl_right;
	struct vm_area *		vm_next_share;
	struct vm_area **		vm_pprev_share;
};

/*
 * Virtual memory area operations.
 */
struct vm_operations {
	void (*open)(struct vm_area *);
	void (*close)(struct vm_area *);
	void (*unmap)(struct vm_area *, unsigned long, size_t);
	struct page *(*nopage)(struct vm_area *, unsigned long);
	int (*swapout)(struct vm_area *, struct page *);
};

void init_bios_map(struct multiboot_tag_mmap *mbi_mmap, unsigned long *mem_upper);
int bios_map_address_available(unsigned long addr);
int bios_map_add_entry(unsigned long start, unsigned long end, int type);
void init_mem(unsigned long kernel_start, unsigned long kernel_end, unsigned long mem_upper);
void *kmalloc(size_t size);
void kfree(void *p);
void kheap_init();
void si_meminfo(struct sysinfo *info);

#endif
