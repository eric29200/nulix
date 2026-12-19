#include <fs/fs.h>
#include <mm/highmem.h>
#include <mm/swap.h>
#include <proc/sched.h>
#include <proc/softirq.h>
#include <x86/interrupt.h>
#include <drivers/block/blk_dev.h>
#include <stdio.h>
#include <string.h>

#define NR_NODES		8
#define NR_FREE_PAGES_LOW	64	/* start to reclaim memory */
#define NR_FREE_PAGES_MIN	32	/* reserved for interrupts and memory reclaim */
#define NR_FREE_PAGES_HIGHUSER	4096	/* kernel pages that user can't take, if there is high memory */
#define MAX_RECLAIM_RETRIES	50

/*
 * Memory node.
 */
struct node {
	struct zone *		zone;
	size_t			order;
	size_t			order_nr_pages;
	struct list_head	free_pages;
};

/*
 * Memory zone.
 */
struct zone {
	size_t			nr_free_pages;
	struct node		nodes[NR_NODES];
};

/* Memory zones */
static struct zone zones[NR_ZONES];
unsigned long totalram_pages = 0;

/*
 * Get number of free pages.
 */
unsigned long nr_free_pages()
{
	unsigned long ret = 0;
	int i;

	for (i = 0; i < NR_ZONES; i++)
		ret += zones[i].nr_free_pages;

	return ret;
}

/*
 * Find suitable node : all pages must fit in node and first page address must be aligned on node size.
 */
static struct node *find_node(unsigned long address, int priority, size_t count)
{
	struct zone *zone = &zones[priority];
	struct node *node;

	/* try with max order first */
	node = &zone->nodes[NR_NODES - 1];

	/* find suitable node */
	while (count < node->order_nr_pages || (address & (node->order_nr_pages * PAGE_SIZE - 1)))
		node--;

	return node;
}

/*
 * Add to free pages.
 */
static void __add_to_free_pages(struct page *pages, int priority, size_t count)
{
	unsigned long address = (pages - page_array) * PAGE_SIZE;
	struct zone *zone = &zones[priority];
	struct node *node;
	size_t i;

	/* try with max order first */
	node = &zone->nodes[NR_NODES - 1];

	for (i = 0; i < count; ) {
		/* find suitable node */
		node = find_node(address, priority, count - i);

		/* add pages to node */
		list_add_tail(&pages[i].list, &node->free_pages);
		pages[i].private = node;

		/* skip pages */
		i += node->order_nr_pages;
		address += node->order_nr_pages * PAGE_SIZE;
	}

	/* update number of free pages */
	zones[priority].nr_free_pages += count;
}

/*
 * Delete from free pages.
 */
static void __delete_from_free_pages(struct page *pages)
{
	struct node *node = pages->private;

	/* update number of free pages */
	node->zone->nr_free_pages -= node->order_nr_pages;

	/* remove pages from free list */
	pages->private = NULL;
	list_del(&pages->list);
}

/*
 * Find free node for "order" pages allocation.
 */
static struct node *__find_free_node(int priority, unsigned long order)
{
	struct zone *zone;

	/* no free page in the zone */
	zone = &zones[priority];
	if (!zone->nr_free_pages)
		return NULL;

	/* find smallest node with free pages */
	for (; order < NR_NODES; order++)
		if (!list_empty(&zone->nodes[order].free_pages))
			return &zone->nodes[order];

	return NULL;
}

/*
 * Get order of a size.
 */
unsigned long get_order(size_t size)
{
	int order = -1;

	size = (size - 1) >> (PAGE_SHIFT - 1);
	do {
		size >>= 1;
		order++;
	} while (size);

	return order;
}

/*
 * Reclaim pages, when memory is low (returns number of reclaimed pages).
 */
static int try_to_free_pages(int zone)
{
	int count = SWAP_CLUSTER_MAX, priority = 6;

	/* allocates needed to write pages must not reclaime pages recursively */
	current->memalloc++;

	do {
		/* shrink dentries */
		shrink_dcache_memory(priority);

		/* try to free clean pages */
		while (shrink_mmap(priority, zone))
			if (!--count)
				goto done;

		/* not enough clean pages : write dirty buffers */
		if (priority == 5)
			sync_buffers(0);

		/* try to swap out */
		while (swap_out(priority, zone))
			if (!--count)
				goto done;
	} while (--priority > 0);

done:
	current->memalloc--;
	return SWAP_CLUSTER_MAX - count;
}

/*
 * Check if pages can be allocated in a zone : last pages are reserved for interrupts and for memory reclaim.
 */
static int zone_available(int zone, unsigned long order)
{
	if (in_interrupt() || current->memalloc)
		return 1;

	/* no reserve in high memory */
	if (zone != GFP_KERNEL)
		return 1;

	return zones[zone].nr_free_pages >= NR_FREE_PAGES_MIN + (1UL << order);
}

static int kernel_zone_available_for_user(unsigned long order)
{
	if (highmem_start_page < &page_array[nr_pages] && zones[GFP_KERNEL].nr_free_pages < NR_FREE_PAGES_HIGHUSER)
		return 0;

	return zone_available(GFP_KERNEL, order);
}

/*
 * Get free pages.
 */
struct page *__get_free_pages(int priority, unsigned long order)
{
	size_t npages = 1 << order;
	unsigned long flags;
	struct node *node;
	struct page *page;
	int retries = 0;

	/* check order */
	if (order >= NR_NODES) {
		printk("Page allocation failed: can't allocate pages (priority %d, order %d)\n", priority, order);
		return NULL;
	}

	for (;;) {
		/* disable interrupts */
		irq_save(flags);

		/* find free node */
		if (zone_available(priority, order)) {
			node = __find_free_node(priority, order);
			if (node)
				goto found;
		}

		/* try to use kernel pages */
		if (priority != GFP_KERNEL && kernel_zone_available_for_user(order)) {
			node = __find_free_node(GFP_KERNEL, order);
			if (node)
				goto found;
		}

		/* restore interrupts */
		irq_restore(flags);

		/* can't reclaim memory */
		if (in_interrupt() || current->memalloc)
			break;

		/* reclaim memory */
		if (try_to_free_pages(priority) && !order)
			retries = 0;

		/* give up or wait for pages being written */
		if (++retries > MAX_RECLAIM_RETRIES)
			break;
		if (retries > 1)
			blk_wait_memory();
	}

	return NULL;
found:
	/* get first free page */
	page = list_first_entry(&node->free_pages, struct page, list);
	page->inode = NULL;
	page->offset = 0;
	page->buffers = NULL;
	page->count = 1;
	page->flags = 0;
	__delete_from_free_pages(page);

	/* add remaining pages to free list */
	if (order != node->order)
		__add_to_free_pages(page + npages, page->priority, node->order_nr_pages - npages);

	/* restore interrupts */
	irq_restore(flags);

	/* low memory : reclaim pages */
	if (!in_interrupt() && !current->memalloc && zones[GFP_KERNEL].nr_free_pages < NR_FREE_PAGES_LOW)
		try_to_free_pages(GFP_KERNEL);

	return page;
}

/*
 * Free pages.
 */
void __free_pages(struct page *page, unsigned long order)
{
	unsigned long flags;

	if (!page || PageReserved(page))
		return;

	/* disable interrupts */
	irq_save(flags);

	page->count--;
	if (!page->count) {
		page->inode = NULL;
		__add_to_free_pages(page, page->priority, 1 << order);
	}

	/* restore interrupts */
	irq_restore(flags);
}

/*
 * Get a free page.
 */
void *get_free_pages(unsigned long order)
{
	struct page *page;

	/* get a free page */
	page = __get_free_pages(GFP_KERNEL, order);
	if (!page)
		return NULL;

	/* make virtual address */
	return page_address(page);
}

/*
 * Free a page.
 */
void free_pages(void *address, unsigned long order)
{
	unsigned long page_idx;

	/* get page index */
	page_idx = MAP_NR((unsigned long) address);

	/* free page */
	if (page_idx && page_idx < nr_pages)
		__free_pages(&page_array[page_idx], order);
}

/*
 * Init a zone.
 */
static void __init_zone(int priority)
{
	unsigned long order, start = 0, end = 0, addr, i;
	struct zone *zone = &zones[priority];
	struct page *first_free_page = NULL;

	/* clear number of free pages */
	zone->nr_free_pages = 0;

	/* init nodes */
	for (order = 0; order < NR_NODES; order++) {
		zone->nodes[order].zone = &zones[priority];
		zone->nodes[order].order = order;
		zone->nodes[order].order_nr_pages = (1 << order);
		INIT_LIST_HEAD(&zone->nodes[order].free_pages);
	}

	/* kernel pages from 0 to PAGE_OFFSET */
	if (priority == GFP_KERNEL) {
		start = 0;
		end = __pa(KPAGE_END);
	} else if (priority == GFP_HIGHUSER) {
		start = __pa(KPAGE_END);
		end = nr_pages * PAGE_SIZE;
	}

	/* for each page */
	for (addr = start, i = start / PAGE_SIZE; i < nr_pages && addr < end; i++, addr += PAGE_SIZE) {
		/* set priority */
		page_array[i].priority = priority;
		init_waitqueue_head(&page_array[i].wait);

		/* page not available */
		if (!bios_map_address_available(addr)) {
			page_array[i].count = 1;
			page_array[i].flags |= (1 << PG_reserved);

			if (first_free_page) {
				__add_to_free_pages(first_free_page, priority, &page_array[i] - first_free_page);
				totalram_pages += &page_array[i] - first_free_page;
			}

			first_free_page = NULL;
			continue;
		}

		/* set first free page */
		if (!first_free_page)
			first_free_page = &page_array[i];
	}

	/* add last free pages */
	if (first_free_page) {
		__add_to_free_pages(first_free_page, priority, &page_array[i] - first_free_page);
		totalram_pages += &page_array[i] - first_free_page;
	}
}

/*
 * Init page allocation.
 */
int init_page_alloc(unsigned long kernel_start, unsigned long kernel_end)
{
	int ret;

	/* allocate global pages array */
	page_array = (struct page *) __va(kernel_end);
	kernel_end += sizeof(struct page) * nr_pages;
	memset(page_array, 0, sizeof(struct page) * nr_pages);

	/* reserve first page */
	ret = bios_map_add_entry(0, PAGE_SIZE, MULTIBOOT_MEMORY_RESERVED);
	if (ret)
		return ret;

	/* reserve memory for kernel code */
	ret = bios_map_add_entry(kernel_start, kernel_end, MULTIBOOT_MEMORY_RESERVED);
	if (ret)
		return ret;

	/* init zones */
	__init_zone(GFP_KERNEL);
	__init_zone(GFP_HIGHUSER);

	/* set first high mem page */
	if (nr_pages > __pa(KPAGE_END) / PAGE_SIZE)
		highmem_start_page = &page_array[__pa(KPAGE_END) / PAGE_SIZE];
	else
		highmem_start_page = &page_array[nr_pages];

	return 0;
}
