#ifndef _HIGHMEM_H_
#define _HIGHMEM_H_

#include <mm/paging.h>
#include <string.h>

/* on x86_64, all physical memory is mapped in kernel space : high pages are just out of reach of devices */
#ifdef __x86_64__
#define HIGHMEM_MAPPED		1
#else
#define HIGHMEM_MAPPED		0
#endif

#define LAST_PKMAP		1024
#define LAST_PKMAP_MASK		(LAST_PKMAP - 1)

#define PKMAP_ATOMIC		0			/* entry used in interrupts */

#define PKMAP_NR(vaddr)		(((vaddr) - PKMAP_BASE) >> PAGE_SHIFT)
#define PKMAP_ADDR(nr)		(PKMAP_BASE + ((nr) << PAGE_SHIFT))

extern pte_t *pkmap_page_table;
extern struct page *highmem_start_page;

void *kmap(struct page *page);
void kunmap(struct page *page);
void clear_user_highpage(struct page *page);
void clear_user_highpage_partial(struct page *page, off_t offset);
void copy_user_highpage(struct page *dst, struct page *src);
struct buffer_head *create_bounce(int rw, struct buffer_head *bh_orig);
void *bh_kmap(struct buffer_head *bh);
void bh_kunmap(struct buffer_head *bh);

#endif
