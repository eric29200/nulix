/*
 * GRUB starts the kernel in 32 bits protected mode, without paging : create boot page tables and switch to long mode.
 */
.global loader
.global kernel_stack
.extern start_x86

#define KSTACK_SIZE	 	0x100000	/* size of kernel stack = 1 MB */
#define MB_HEADER_MAGIC		0xe85250d6
#define MB_HEADER_FLAGS		0

#define KERNEL_BASE		0xFFFFFFFF80000000
#define PA(sym)			((sym) - KERNEL_BASE)

#define BOOT_CSEG		0x08
#define BOOT_DSEG		0x10

#define PAGE_TABLE		0x003		/* present | rw */
#define PAGE_LARGE		0x083		/* present | rw | 2 MB page */

#define CR0_PG			0x80000000
#define CR4_PAE			0x00000020
#define MSR_EFER		0xC0000080
#define EFER_LME		0x00000100
#define CPUID_LM		0x20000000

.section .multiboot, "a"			/* multiboot2 section */
.align 8
mb_header_start:
	.long MB_HEADER_MAGIC
	.long MB_HEADER_FLAGS
	.long mb_header_end - mb_header_start
	.long -(MB_HEADER_MAGIC + MB_HEADER_FLAGS + (mb_header_end - mb_header_start))

.align 8
mb_fb_start:
	.word 5
	.word 1
	.long mb_fb_end - mb_fb_start
	.long 0
	.long 0
	.long 0
mb_fb_end:

.align 8
mb_tag_end:
	.word 0
	.word 0
	.long 8
mb_header_end:

.section .bss					/* kernel stack and boot page tables */
.align 0x1000
kernel_stack_ptr:
	.skip KSTACK_SIZE
kernel_stack:

boot_pgd:
	.skip 0x1000
boot_pud:					/* first 4 GB (at 0 and at PAGE_OFFSET) */
	.skip 0x1000
boot_pud_kernel:				/* first GB (at KERNEL_BASE) */
	.skip 0x1000
boot_pmd:					/* 4 directories of 2 MB pages */
	.skip 0x4000

.section .boot, "ax"				/* linked at its physical address */
.code32
loader:
	cld
	mov %eax, %edi				/* start_x86 first argument = multiboot magic */
	mov %ebx, %esi				/* start_x86 second argument = multiboot header pointer */

	mov $0x80000000, %eax			/* check if this cpu has long mode */
	cpuid
	cmp $0x80000001, %eax
	jb no_long_mode
	mov $0x80000001, %eax
	cpuid
	test $CPUID_LM, %edx
	jz no_long_mode

	mov $PA(boot_pmd), %ebx			/* map the first 4 GB with 2 MB pages */
	mov $PAGE_LARGE, %eax
	mov $2048, %ecx
1:
	mov %eax, (%ebx)			/* (high part is always 0) */
	add $0x200000, %eax
	add $8, %ebx
	loop 1b

	mov $(PA(boot_pmd) + PAGE_TABLE), %eax
	mov %eax, PA(boot_pud)
	mov %eax, PA(boot_pud_kernel) + 510 * 8
	add $0x1000, %eax
	mov %eax, PA(boot_pud) + 8
	add $0x1000, %eax
	mov %eax, PA(boot_pud) + 16
	add $0x1000, %eax
	mov %eax, PA(boot_pud) + 24

	mov $(PA(boot_pud) + PAGE_TABLE), %eax
	mov %eax, PA(boot_pgd)			/* identity mapping */
	mov %eax, PA(boot_pgd) + 273 * 8	/* PAGE_OFFSET */
	mov $(PA(boot_pud_kernel) + PAGE_TABLE), %eax
	mov %eax, PA(boot_pgd) + 511 * 8	/* KERNEL_BASE */

	mov %cr4, %eax				/* enable 64 bits page tables */
	or $CR4_PAE, %eax
	mov %eax, %cr4
	mov $PA(boot_pgd), %eax
	mov %eax, %cr3

	mov $MSR_EFER, %ecx			/* enable long mode */
	rdmsr
	or $EFER_LME, %eax
	wrmsr

	mov %cr0, %eax				/* enable paging */
	or $CR0_PG, %eax
	mov %eax, %cr0

	lgdt boot_gdt_ptr			/* jump to 64 bits code */
	ljmp $BOOT_CSEG, $loader_64

no_long_mode:
	hlt					/* 32 bits cpu : can't do anything */
	jmp no_long_mode

.code64
loader_64:
	mov $BOOT_DSEG, %eax
	mov %eax, %ds
	mov %eax, %es
	mov %eax, %fs
	mov %eax, %gs
	mov %eax, %ss

	mov $kernel_stack, %rsp			/* point rsp to the start of the stack (end of memory area) */
	xor %ebp, %ebp

	mov $start_x86, %rax		/* call main C function */
	call *%rax

.loop:
	hlt					/* loop forever */
	jmp .loop

.align 8
boot_gdt:
	.quad 0
	.quad 0x00AF9A000000FFFF		/* kernel code (64 bits) */
	.quad 0x00CF92000000FFFF		/* kernel data */
boot_gdt_end:

boot_gdt_ptr:
	.word boot_gdt_end - boot_gdt - 1
	.long boot_gdt

.section .note.GNU-stack, "", @progbits
