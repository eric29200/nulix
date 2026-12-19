ENTRY(loader)

/* kernel is loaded at 1 MB, and linked in the last 2 GB of the address space (-mcmodel=kernel) */
KERNEL_BASE = 0xFFFFFFFF80000000;

SECTIONS {
	. = 0x00100000;
	kernel_start = . + KERNEL_BASE;

	/* boot code runs without paging : linked at its physical address */
	.boot :
	{
		*(.multiboot)
		*(.boot)
	}

	. += KERNEL_BASE;

	.text ALIGN (0x1000) : AT (ADDR (.text) - KERNEL_BASE)
	{
		*(.text)
		*(.text.*)
	}

	. = ALIGN (0x1000);
	kernel_text_end = .;

	.rodata ALIGN (0x1000) : AT (ADDR (.rodata) - KERNEL_BASE)
	{
		*(.rodata)
		*(.rodata.*)
	}

	.data ALIGN (0x1000) : AT (ADDR (.data) - KERNEL_BASE)
	{
		*(.data)
		*(.data.*)
	}

	.bss ALIGN (0x1000) : AT (ADDR (.bss) - KERNEL_BASE)
	{
		*(COMMON)
		*(.bss)
		*(.bss.*)
	}

	kernel_end = .;

	/DISCARD/ :
	{
		*(.note.gnu.property)
		*(.eh_frame)
	}
}
