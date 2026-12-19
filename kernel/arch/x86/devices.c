#include <drivers/pci/pci.h>
#include <drivers/block/ide.h>
#include <drivers/block/floppy.h>
#include <drivers/char/console.h>
#include <drivers/char/keyboard.h>
#include <drivers/char/mouse.h>
#include <drivers/net/rtl8139.h>
#include <drivers/virtio/virtio.h>
#include <kernel.h>
#include <stdio.h>

/*
 * Init devices of a PC.
 */
void init_arch_devices()
{
	/* init pci devices */
	printk("PCI devices Init\n");
	if (init_pci())
		printk("PCI devices Init error\n");

	/* init keyboard and speaker */
	printk("PC keyboard Init\n");
	if (init_pc_keyboard())
		printk("PC keyboard Init error\n");
	init_pc_speaker();

	/* init mouse */
	printk("Mouse Init\n");
	if (init_mouse())
		printk("Mouse Init error\n");

	/* init realtek 8139 device */
	printk("Realtek 8139 card Init\n");
	if (init_rtl8139())
		printk("Realtek 8139 card Init error\n");

	/* init ide devices */
	printk("IDE devices Init\n");
	if (init_ide())
		printk("IDE devices Init error\n");

	/* init floppy devices */
	printk("Floppy devices Init\n");
	if (init_floppy())
		printk("Floppy devices Init error\n");

	/* init virtio */
	printk("Virtio Init\n");
	if (init_virtio())
		printk("Virtio Init error\n");
}
