#include <asm/gdt.h>
#include <stddef.h>
#include <string.h>

#define GDT_NR_ENTRIES		7

/*
 * Global Descriptor Table entry pointer.
 */
struct gdt_ptr {
	uint16_t	limit;
	uint64_t	base;
} __attribute__((packed));

/*
 * Task State Segment : only used to find kernel stack on interrupts.
 */
struct tss_entry {
	uint32_t	reserved0;
	uint64_t	rsp0;
	uint64_t	rsp1;
	uint64_t	rsp2;
	uint64_t	reserved1;
	uint64_t	ist[7];
	uint64_t	reserved2;
	uint16_t	reserved3;
	uint16_t	iomap_base;
} __attribute__((packed));

/* Global Descriptor Table */
static uint64_t gdt[GDT_NR_ENTRIES];
static struct gdt_ptr gdt_ptr;
static struct tss_entry tss_entry;

/* kernel stack used by system calls (defined in arch/x86/x86_64/setup.S) */
extern unsigned long syscall_kernel_sp;

/*
 * Load Task State Segment.
 */
void load_tss(unsigned long sp0)
{
	tss_entry.rsp0 = sp0;
	syscall_kernel_sp = sp0;
}

/*
 * Make a Global Descriptor Table entry.
 */
static uint64_t gdt_make_entry(uint32_t base, uint32_t limit, uint64_t flags)
{
	uint64_t entry;

	entry = limit & 0xFFFF;
	entry |= (uint64_t) (base & 0xFFFFFF) << 16;
	entry |= flags << 40;
	entry |= (uint64_t) ((limit >> 16) & 0xF) << 48;
	entry |= (uint64_t) (base >> 24) << 56;

	return entry;
}

/*
 * Init the Global Descriptor Table.
 */
void init_gdt()
{
	unsigned long tss_base = (unsigned long) &tss_entry;

	/* set gdt */
	gdt_ptr.base = (unsigned long) &gdt;
	gdt_ptr.limit = sizeof(gdt) - 1;

	/* create kernel and user code/data segments */
	memset(gdt, 0, sizeof(gdt));
	gdt[GDT_ENTRY_KERNEL_CS] = gdt_make_entry(0, 0xFFFFF, DESC_CODE64);
	gdt[GDT_ENTRY_KERNEL_DS] = gdt_make_entry(0, 0xFFFFF, DESC_DATA32);
	gdt[GDT_ENTRY_USER_CS] = gdt_make_entry(0, 0xFFFFF, DESC_CODE64 | DESC_USER);
	gdt[GDT_ENTRY_USER_DS] = gdt_make_entry(0, 0xFFFFF, DESC_DATA32 | DESC_USER);

	/* tss descriptor uses 2 entries (64 bits base address) */
	gdt[GDT_ENTRY_TSS] = gdt_make_entry(tss_base, sizeof(struct tss_entry) - 1, DESC_TSS32);
	gdt[GDT_ENTRY_TSS + 1] = tss_base >> 32;

	/* init tss */
	memset(&tss_entry, 0, sizeof(struct tss_entry));
	tss_entry.iomap_base = sizeof(struct tss_entry);

	/* flush gdt */
	gdt_flush((unsigned long) &gdt_ptr);

	/* flush tss */
	tss_flush(SEGMENT_SEL(GDT_ENTRY_TSS, DPL_KERNEL));
}
