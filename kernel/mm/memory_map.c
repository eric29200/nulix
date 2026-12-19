#include <mm/paging.h>
#include <mm/mm.h>
#include <stdio.h>
#include <stderr.h>

#define NR_MEMORY_MAP_ENTRIES	32

/*
 * Memory map entry.
 */
struct memory_map_entry {
	unsigned long	start;
	unsigned long	end;
	int		type;
};

/* memory map */
static struct memory_map_entry memory_map[NR_MEMORY_MAP_ENTRIES];
static size_t nr_entries = 0;

/* end of available memory */
static unsigned long mem_end = 0;

/* size of available memory above physical address limit */
static uint64_t mem_ignored = 0;

/*
 * Is an address available ?
 */
int memory_map_address_available(unsigned long addr)
{
	int ret = 0;
	size_t n;

	for (n = 0; n < nr_entries; n++)
		if (addr >= memory_map[n].start && addr < memory_map[n].end && memory_map[n].type == MEMORY_AVAILABLE)
			ret = 1;

	for (n = 0; n < nr_entries; n++)
		if (addr >= memory_map[n].start && addr < memory_map[n].end && memory_map[n].type != MEMORY_AVAILABLE)
			ret = 0;

	return ret;
}

/*
 * Add an entry (called by the architecture at boot, for each memory area).
 */
int memory_map_add_entry(uint64_t start, uint64_t end, int type)
{
	/* limit to usable physical addresses */
	if (end > PHYS_MEM_MAX) {
		if (type == MEMORY_AVAILABLE)
			mem_ignored += end - (start > PHYS_MEM_MAX ? start : PHYS_MEM_MAX);
		end = PHYS_MEM_MAX;
	}
	if (start >= end)
		return 0;

	/* no available entry */
	if (nr_entries >= NR_MEMORY_MAP_ENTRIES)
		return -ENOENT;

	/* add entry */
	memory_map[nr_entries].start = start;
	memory_map[nr_entries].end = end;
	memory_map[nr_entries].type = type;
	nr_entries++;

	/* update end of memory */
	if (type == MEMORY_AVAILABLE && end > mem_end)
		mem_end = end;

	return 0;
}

/*
 * Get the end of available memory.
 */
unsigned long memory_map_end()
{
	/* print ignored memory */
	if (mem_ignored)
		printk("Memory : %uMB ignored, above physical address limit\n", (uint32_t) (mem_ignored >> 20));

	return mem_end;
}
