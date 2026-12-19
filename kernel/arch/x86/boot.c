#include <asm/gdt.h>
#include <interrupt.h>
#include <grub/multiboot2.h>
#include <drivers/char/serial.h>
#include <drivers/video/fb.h>
#include <mm/mm.h>
#include <kernel.h>
#include <stdio.h>
#include <stderr.h>

/* kernel entry point (defined in arch/x86/$(ARCH)/boot.S) */
extern unsigned long loader;

/*
 * Parse memory map.
 */
static void parse_memory_map(struct multiboot_tag_mmap *mbi_mmap)
{
	struct multiboot_mmap_entry *entry;
	uint8_t *ptr, *ptr_end;

	/* for each entry */
	ptr = (uint8_t *) mbi_mmap->entries;
	ptr_end = (uint8_t *) mbi_mmap + mbi_mmap->size;
	for (; (size_t) (ptr_end - ptr) >= mbi_mmap->entry_size; ptr += mbi_mmap->entry_size) {
		entry = (struct multiboot_mmap_entry *) ptr;
		memory_map_add_entry(entry->addr, entry->addr + entry->len,
			entry->type == MULTIBOOT_MEMORY_AVAILABLE ? MEMORY_AVAILABLE : MEMORY_RESERVED);
	}
}

/*
 * Parse framebuffer.
 */
static void parse_framebuffer(struct multiboot_tag_framebuffer *tag_fb)
{
	struct boot_framebuffer *fb = &boot_framebuffer;

	fb->phys_addr = tag_fb->common.framebuffer_addr;
	fb->pitch = tag_fb->common.framebuffer_pitch;
	fb->width = tag_fb->common.framebuffer_width;
	fb->height = tag_fb->common.framebuffer_height;
	fb->bpp = tag_fb->common.framebuffer_bpp;

	switch (tag_fb->common.framebuffer_type) {
		case MULTIBOOT_FRAMEBUFFER_TYPE_EGA_TEXT:
			fb->ops = &fb_text_ops;
			break;
		case MULTIBOOT_FRAMEBUFFER_TYPE_RGB:
			fb->red.offset = tag_fb->framebuffer_red_field_position;
			fb->red.length = tag_fb->framebuffer_red_mask_size;
			fb->green.offset = tag_fb->framebuffer_green_field_position;
			fb->green.length = tag_fb->framebuffer_green_mask_size;
			fb->blue.offset = tag_fb->framebuffer_blue_field_position;
			fb->blue.length = tag_fb->framebuffer_blue_mask_size;
			fb->ops = &fb_rgb_ops;
			break;
	}
}

/*
 * Parse multiboot header.
 */
static int parse_mboot(uint32_t mbi_magic, unsigned long mbi_addr)
{
	struct multiboot_tag *tag;

	/* check magic number */
	if (mbi_magic != MULTIBOOT2_BOOTLOADER_MAGIC)
		return -EINVAL;

	/* check alignement */
	if (mbi_addr & 7)
		return -EINVAL;

	/* parse all multi boot tags */
	for (tag = (struct multiboot_tag *) (mbi_addr + 8);
			 tag->type != MULTIBOOT_TAG_TYPE_END;
			 tag = (struct multiboot_tag *) ((multiboot_uint8_t *) tag + ((tag->size + 7) & ~7))) {

		switch (tag->type) {
			case MULTIBOOT_TAG_TYPE_CMDLINE:
				set_command_line(((struct multiboot_tag_string *) tag)->string);
				break;
			case MULTIBOOT_TAG_TYPE_BOOT_LOADER_NAME:
				printk("Boot loader name = %s\n", ((struct multiboot_tag_string *) tag)->string);
				break;
			case MULTIBOOT_TAG_TYPE_MODULE:
				printk("Module at 0x%x-0x%x. Command line %s\n",
					((struct multiboot_tag_module *) tag)->mod_start,
					((struct multiboot_tag_module *) tag)->mod_end,
					((struct multiboot_tag_module *) tag)->cmdline);
				break;
			case MULTIBOOT_TAG_TYPE_BASIC_MEMINFO:
				printk("mem_lower = %uKB, mem_upper = %uKB\n",
					((struct multiboot_tag_basic_meminfo *) tag)->mem_lower,
					((struct multiboot_tag_basic_meminfo *) tag)->mem_upper);
				break;
			case MULTIBOOT_TAG_TYPE_MMAP:
				parse_memory_map((struct multiboot_tag_mmap *) tag);
				break;
			case MULTIBOOT_TAG_TYPE_BOOTDEV:
				printk("Boot device 0x%x,%u,%u\n",
					((struct multiboot_tag_bootdev *) tag)->biosdev,
					((struct multiboot_tag_bootdev *) tag)->slice,
					((struct multiboot_tag_bootdev *) tag)->part);
				break;
			case MULTIBOOT_TAG_TYPE_FRAMEBUFFER:
				parse_framebuffer((struct multiboot_tag_framebuffer *) tag);
				break;
		}
	}

	return 0;
}

/*
 * First C function, called by arch/x86/$(ARCH)/boot.S.
 */
void start_x86(uint32_t mbi_magic, unsigned long mbi_addr)
{
	/* disable interrupts */
	irq_disable();

	/* init serial console */
	init_serial_console();

	/* parse multiboot header */
	if (parse_mboot(mbi_magic, mbi_addr))
		return;

	/* print grub informations */
	printk("Loading at linear address = 0x%x\n", loader);

	/* init gdt */
	printk("Global Descriptor Table Init\n");
	init_gdt();

	/* start kernel */
	kmain();
}
