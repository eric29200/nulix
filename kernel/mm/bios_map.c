#include <grub/multiboot2.h>
#include <x86/pgtable.h>
#include <string.h>
#include <stdio.h>
#include <stderr.h>

#define NR_BIOS_MAP_ENTRIES	32

/*
 * Bios map structure.
 */
struct bios_map {
	unsigned long	start;
	unsigned long	end;
	int 		type;
};

/* bios map */
static struct bios_map bios_map[NR_BIOS_MAP_ENTRIES];
static size_t nr_entries = 0;

/*
 * Is an address available ?
 */
int bios_map_address_available(unsigned long addr)
{
	int ret = 0;
	size_t n;

	for (n = 0; n < nr_entries; n++)
		if (addr >= bios_map[n].start && addr < bios_map[n].end && bios_map[n].type == MULTIBOOT_MEMORY_AVAILABLE)
			ret = 1;

	for (n = 0; n < nr_entries; n++)
		if (addr >= bios_map[n].start && addr < bios_map[n].end && bios_map[n].type != MULTIBOOT_MEMORY_AVAILABLE)
			ret = 0;

	return ret;
}

/*
 * Add an entry.
 */
int bios_map_add_entry(unsigned long start, unsigned long end, int type)
{
	/* no available entry */
	if (nr_entries >= NR_BIOS_MAP_ENTRIES)
		return -ENOENT;

	/* add entry */
	bios_map[nr_entries].start = start;
	bios_map[nr_entries].end = end;
	bios_map[nr_entries].type = type;
	nr_entries++;

	return 0;
}

/*
 * Init bios map and get the end of available memory.
 */
void init_bios_map(struct multiboot_tag_mmap *mbi_mmap, unsigned long *mem_end)
{
	struct multiboot_mmap_entry *entry;
	uint64_t start, end, ignored = 0;
	uint8_t *ptr, *ptr_end;

	/* reset bios map */
	*mem_end = 0;
	memset(bios_map, 0, sizeof(struct bios_map) * NR_BIOS_MAP_ENTRIES);

	/* for each entry */
	ptr = (uint8_t *) mbi_mmap->entries;
	ptr_end = (uint8_t *) mbi_mmap + mbi_mmap->size;
	for (; (size_t) (ptr_end - ptr) >= mbi_mmap->entry_size; ptr += mbi_mmap->entry_size) {
		entry = (struct multiboot_mmap_entry *) ptr;
		start = entry->addr;
		end = entry->addr + entry->len;

		/* limit to usable physical addresses */
		if (end > PHYS_MEM_MAX) {
			if (entry->type == MULTIBOOT_MEMORY_AVAILABLE)
				ignored += end - (start > PHYS_MEM_MAX ? start : PHYS_MEM_MAX);
			end = PHYS_MEM_MAX;
		}
		if (start >= end)
			continue;

		/* add mapping */
		if (bios_map_add_entry(start, end, entry->type))
			continue;

		/* update end of memory */
		if (entry->type == MULTIBOOT_MEMORY_AVAILABLE && end > *mem_end)
			*mem_end = end;
	}

	/* print ignored memory */
	if (ignored)
		printk("Memory : %uMB ignored, above physical address limit\n", (uint32_t) (ignored >> 20));
}
