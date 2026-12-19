#include <interrupt.h>
#include <asm/cpu.h>
#include <time.h>
#include <mm/mm.h>
#include <drivers/char/mem.h>
#include <drivers/char/misc.h>
#include <drivers/char/serial.h>
#include <drivers/char/tty.h>
#include <drivers/char/keyboard.h>
#include <drivers/char/mouse.h>
#include <drivers/pci/pci.h>
#include <drivers/block/blk_dev.h>
#include <drivers/block/ide.h>
#include <drivers/block/loop.h>
#include <drivers/block/floppy.h>
#include <drivers/video/fb.h>
#include <drivers/net/rtl8139.h>
#include <drivers/net/loopback.h>
#include <drivers/virtio/virtio.h>
#include <net/inet/net.h>
#include <ipc/ipc.h>
#include <proc/sched.h>
#include <proc/binfmt.h>
#include <proc/tqueue.h>
#include <sys/syscall.h>
#include <fs/minix_fs.h>
#include <fs/cramfs_fs.h>
#include <fs/ext2_fs.h>
#include <fs/proc_fs.h>
#include <fs/tmp_fs.h>
#include <fs/iso_fs.h>
#include <fs/devpts_fs.h>
#include <fs/v9fs_fs.h>
#include <stdio.h>
#include <string.h>
#include <stderr.h>
#include <fcntl.h>
#include <dev.h>
#include <kernel.h>

#define COMMAND_LINE_SIZE	512
#define ROOT_DEV_NAME_SIZE	32

/* root device */
static dev_t root_dev;
static char root_dev_name[ROOT_DEV_NAME_SIZE] = { 0 };
static int root_mountflags = MS_RDONLY;

extern unsigned long kernel_start;
extern unsigned long kernel_end;

/* command line */
char saved_command_line[COMMAND_LINE_SIZE] = { 0 };

/*
 * Devices names.
 */
struct dev_name {
	const char *	name;
	dev_t		num;
};

static struct dev_name devices[] = {
	{ "hda",	0x0300 },
	{ "hdb",	0x0310 },
	{ "hdc",	0x0320 },
	{ "hdd",	0x0330 },
	{ NULL,		0x0000 },
};

/*
 * Parse root device.
 */
void parse_root_dev(char *line)
{
	struct dev_name *dev = devices;
	size_t len;

	/* must be a device path */
	if (strncmp(line, "/dev/", 5))
		return;

	/* save root device name */
	strncpy(root_dev_name, line, ROOT_DEV_NAME_SIZE - 1);
	line += 5;

	/* find device */
	for (dev = devices; dev->name; dev++) {
		len = strlen(dev->name);
		if (strncmp(line, dev->name, len) == 0) {
			line += len;
			root_dev = dev->num + (*line - '0');
			return;
		}
	}
}

/*
 * Set kernel command line (called by the architecture).
 */
void set_command_line(const char *command_line)
{
	char buf[COMMAND_LINE_SIZE] = { 0 }, *line = buf, *next;

	/* save command line */
	strncpy(saved_command_line, command_line, COMMAND_LINE_SIZE - 1);
	strncpy(buf, command_line, COMMAND_LINE_SIZE - 1);
	printk("Command line = %s\n", saved_command_line);

	for (next = line; next; line = next) {
		/* end option */
		next = strchr(line, ' ');
		if (next)
			*next++ = 0;

		/* root device option */
		if (strncmp(line, "root=", 5) == 0) {
			parse_root_dev(line + 5);
			continue;
		}

		/* read only option */
		if (strcmp(line, "ro") == 0) {
			root_mountflags |= MS_RDONLY;
			continue;
		}

		/* read write option */
		if (strcmp(line, "rw") == 0) {
			root_mountflags &= ~MS_RDONLY;
			continue;
		}
	}
}

/*
 * Idle task.
 */
static void cpu_idle()
{
	for (;;) {
		/* reschedule if needed */
		irq_disable();
		if (current->need_resched) {
			irq_enable();
			schedule();
			continue;
		}

		/* wait for next interrupt */
		safe_halt();
	}
}

/*
 * Nulix init (second phase).
 */
static void kinit(struct task *task)
{
	UNUSED(task);

	/* init memory devices */
	printk("Memory devices Init\n");
	if (init_mem_devices())
		printk("Memory devices Init error\n");

	/* init misc devices */
	printk("Misc devices Init\n");
	if (init_misc_devices())
		printk("Misc devices Init error\n");

	/* init pci devices */
	printk("PCI devices Init\n");
	if (init_pci())
		printk("PCI devices Init error\n");

	/* init keyboard */
	printk("Keyboard Init\n");
	init_keyboard();

	/* init mouse */
	printk("Mouse Init\n");
	if (init_mouse())
		printk("Mouse Init error\n");

	/* init loopback device */
	printk("Loopback Init\n");
	if (init_loopback())
		printk("Loopback Init error\n");

	/* init realtek 8139 device */
	printk("Realtek 8139 card Init\n");
	if (init_rtl8139())
		printk("Realtek 8139 card Init error\n");

	/* init block devices */
	printk("Block devices Init\n");
	init_blk_dev();

	/* init ide devices */
	printk("IDE devices Init\n");
	if (init_ide())
		printk("IDE devices Init error\n");

	/* init floppy devices */
	printk("Floppy devices Init\n");
	if (init_floppy())
		printk("Floppy devices Init error\n");

	/* init loop devices */
	printk("Loop devices Init\n");
	if (init_loop())
		printk("Loop devices Init error\n");

	/* init frame buffer */
	printk("Frame buffer Init\n");
	if (init_framebuffer_device(&boot_framebuffer))
		panic("Cannot init frame buffer");

	/* init ttys */
	printk("Ttys Init\n");
	if (init_tty(&boot_framebuffer))
		panic("Cannot init ttys");

	/* init virtio */
	printk("Virtio Init\n");
	if (init_virtio())
		printk("Virtio Init error\n");

	/* init binary formats */
	printk("Binary formats Init\n");
	init_binfmt();

	/* register filesystems */
	printk("Register file systems\n");
	if (init_minix_fs())
		panic("Cannot register minix file system");
	if (init_cramfs_fs())
		panic("Cannot register cramfs file system");
	if (init_ext2_fs())
		panic("Cannot register ext2 file system");
	if (init_proc_fs())
		panic("Cannot register proc file system");
	if (init_tmp_fs())
		panic("Cannot register tmp file system");
	if (init_iso_fs())
		panic("Cannot register iso file system");
	if (init_devpts_fs())
		panic("Cannot register devpts file system");
	if (init_v9fs_fs())
		panic("Cannot register 9p file system");

	/* init network protocols */
	printk("Init network protocols\n");
	init_proto();

	/* init network devices */
	printk("Network devices Init\n");
	if (init_net_dev())
		panic("Cannot init network devices");

	/* mount root file system */
	printk("Root file system init\n");
	if (do_mount_root(root_dev, root_dev_name, root_mountflags))
		panic("Cannot mount root file system");

	/* spawn init process */
	if (spawn_init())
		panic("Cannot spawn init process");

	/* create kernel threads */
	kernel_thread(&bdflush, NULL, CLONE_FS | CLONE_FILES | CLONE_SIGHAND, "bdflush");

	/* sleep forever */
	cpu_idle();
}

/*
 * Main nulix function.
 *
 * Called by the architecture with interrupts disabled, when it has :
 *   - registered a console for boot messages
 *   - filled the memory map (memory_map_add_entry()), the command line (set_command_line())
 *     and boot_framebuffer
 */
void kmain()
{
	/* init interrupts */
	printk("Interrupts Init\n");
	init_irq();

	/* init bottom halves */
	printk("Bottom halves Init\n");
	init_timers();
	init_task_queues();

	/* init memory */
	printk("Memory Init\n");
	init_mem(__pa_symbol(&kernel_start), __pa_symbol(&kernel_end), memory_map_end());

	/* init cpu */
	printk("CPU Init\n");
	init_cpu();

	/* init time */
	printk("Time Init\n");
	init_time();

	/* init inodes */
	printk("Inodes init\n");
	init_inode();

	/* init dentries */
	printk("Dentries init\n");
	init_dcache();

	/* init block buffers */
	printk("Block buffers init\n");
	init_buffer();

	/* init IPC resources */
	printk("IPC resources init\n");
	init_ipc();

	/* init system calls */
	printk("System calls Init\n");
	init_syscall();

	/* init processes */
	printk("Processes Init\n");
	if (init_scheduler(kinit))
		panic("Cannot init processes\n");
}
