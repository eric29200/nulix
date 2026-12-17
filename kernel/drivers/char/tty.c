#include <drivers/char/serial.h>
#include <drivers/char/keyboard.h>
#include <drivers/char/termios.h>
#include <drivers/char/tty.h>
#include <proc/sched.h>
#include <proc/softirq.h>
#include <ipc/signal.h>
#include <x86/uaccess.h>
#include <stdio.h>
#include <stderr.h>
#include <ctype.h>
#include <fcntl.h>
#include <time.h>
#include <dev.h>
#include <kd.h>

#define DEV_TTY0		mkdev(DEV_TTY_MAJOR, 0)
#define DEV_TTY			mkdev(DEV_TTYAUX_MAJOR, 0)
#define DEV_CONSOLE		mkdev(DEV_TTYAUX_MAJOR, 1)
#define DEV_PTMX		mkdev(DEV_TTYAUX_MAJOR, 2)

/* global ttys table */
struct tty tty_table[NR_TTYS];

/*
 * Check if there is some data to read.
 */
static int tty_input_available(struct tty *tty)
{
	if (L_CANON(tty))
		return tty->canon_data > 0;

	return !tty_queue_empty(&tty->cooked_queue);
}

/*
 * Get next character from a tty queue.
 */
int tty_queue_getc(struct tty_queue *queue)
{
	int c;

	/* buffer empty */
	if (queue->tail == queue->head)
		return -EAGAIN;

	/* read character */
	c = queue->buf[queue->tail];

	/* update queue */
	queue->tail = (queue->tail + 1) & (TTY_BUF_SIZE - 1);

	return c;
}

/*
 * Put a character in a tty queue.
 */
int tty_queue_putc(struct tty_queue *queue, uint8_t c)
{
	size_t head = (queue->head + 1) & (TTY_BUF_SIZE-1);

	/* queue full */
	if (head == queue->tail)
		return -EAGAIN;

	/* put character */
	queue->buf[queue->head] = c;
	queue->head = head;

	return 0;
}


/*
 * Lookup for a tty.
 */
static struct tty *tty_lookup(dev_t dev)
{
	/* current task tty */
	if (dev == DEV_TTY)
		return current->tty;

 	/* console = always first tty */
	if (dev == DEV_CONSOLE)
		return &tty_table[0];

	/* current active console */
	if (dev == DEV_TTY0)
		return fg_console >= 0 ? &tty_table[fg_console] : NULL;

	/* console */
	if (major(dev) == major(DEV_TTY0) && minor(dev) > 0 && minor(dev) <= NR_CONSOLES)
		return &tty_table[minor(dev) - 1];

	/* pty */
	if (major(dev) == DEV_PTS_MAJOR && minor(dev) < NR_PTYS)
		return &tty_table[NR_CONSOLES + minor(dev)];

	return NULL;
}

/*
 * Open a TTY.
 */
static int __tty_open(struct inode *inode, struct file *filp)
{
	struct tty *tty;
	int noctty, ret;
	dev_t dev;

	/* check inode */
	if (!inode)
		return -EINVAL;

	/* get tty device number */
	dev = inode->i_rdev;

	/* open pty controller */
	if (dev == DEV_PTMX)
		return ptmx_open(filp);

	/* get tty */
	tty = tty_lookup(dev);
	if (!tty)
		return -EINVAL;

	/* attach tty to file */
	filp->f_private = tty;

	/* check if tty must be associated to process */
	noctty = filp->f_flags & O_NOCTTY;
	if (dev == DEV_TTY || dev == DEV_TTY0)
		noctty = 1;

	/* associate tty */
	if (!noctty && current->leader) {
		current->tty = tty;
		tty->session = current->session;
		tty->pgrp = current->pgrp;
	}

	/* specific open */
	if (tty->driver->open) {
		ret = tty->driver->open(tty);
		if (ret)
			return ret;
	}

	/* update reference count */
	tty->count++;

	return 0;
}

/*
 * Check tty count.
 */
static int tty_check_count(struct tty *tty)
{
	int count = 0, i;

	for (i = 0; i < NR_FILE; i++)
		if (filp_table[i].f_count && filp_table[i].f_private == tty)
			count++;

	return count;
}


/*
 * Close a TTY.
 */
static int __tty_release(struct inode *inode, struct file *filp)
{
	struct tty *tty = filp->f_private;

	UNUSED(inode);

	/* specifice close */
	if (tty->driver && tty->driver->close)
		tty->driver->close(tty);

	/* reset termios on last tty release */
	if (!tty_check_count(tty))
		tty->termios = tty->driver->termios;

	/* update reference count */
	tty->count--;

	return 0;
}

/*
 * Read TTY.
 */
static int __tty_read(struct file *filp, char *buf, size_t n, off_t *ppos)
{
	size_t count = 0;
	struct tty *tty;
	int ret = 0, c;

	/* unused offset */
	UNUSED(ppos);

	/* get tty */
	tty = filp->f_private;
	if (!tty)
		return -EINVAL;

	/* read all characters */
	while (count < n) {
		/* no character available */
		while (!tty_input_available(tty)) {
			/* other tty closed */
			if (test_bit(&tty->flags, TTY_OTHER_CLOSED)) {
				ret = -EIO;
				break;
			}

			/* non blocking : return */
			if (filp->f_flags & O_NONBLOCK) {
				ret = -EAGAIN;
				break;
			}

			/* signal received */
			if (signal_pending(current)) {
				ret = -ERESTARTSYS;
				break;
			}

			/* wait for data */
			sleep_on(&tty->wait);
		}

		/* exit on error */
		if (ret)
			break;

		/* deal with packet mode */
		if (tty->packet && count == 0) {
			buf[count++] = TIOCPKT_DATA;
			if (count >= n)
				break;
		}

		/* read next character */
		c = tty_queue_getc(&tty->cooked_queue);
		if (c < 0)
			break;

		/* add char to buffer */
		((uint8_t *) buf)[count++] = c;

		/* end of line : return */
		if (L_CANON(tty) && c == '\n') {
			tty->canon_data--;
			break;
		}

		/* no more characters : break */
		if (!L_CANON(tty) && tty_queue_empty(&tty->cooked_queue))
			break;
	}

	/* wake up linked tty */
	if (tty->link)
		wake_up(&tty->link->wait);

	return count ? (int) count : ret;
}

/*
 * Post a character to tty.
 */
static int opost(struct tty *tty, uint8_t c)
{
	int space;

	/* write queue is full */
	space = tty_queue_left(&tty->write_queue);
	if (!space)
		return -EINVAL;

	/* handle special characters */
	if (O_POST(tty)) {
		switch (c) {
			case '\n':
				if (O_NLCR(tty)) {
					if (space < 2)
						return -EINVAL;

					tty_queue_putc(&tty->write_queue, '\r');
				}
				break;
			case '\r':
				if (O_NOCR(tty))
					return 0;
				if (O_CRNL(tty))
					c = '\n';
				break;
			default:
				if (O_LCUC(tty))
					c = TOUPPER(c);
				break;
		}
	}

	/* post character */
	tty_queue_putc(&tty->write_queue, c);
	return 0;
}

/*
 * Erase a character.
 */
static void eraser(struct tty *tty)
{
	if (tty->cooked_queue.head == tty->canon_head)
		return;

	/* remove last character from cooked queue */
	tty->cooked_queue.head = (tty->cooked_queue.head - 1) & (TTY_BUF_SIZE - 1);

	/* remove last character from screen */
	if (L_ECHO(tty)) {
		opost(tty, '\b');
		opost(tty, ' ');
		opost(tty, '\b');
	}
}

/*
 * Echo a character.
 */
static void echo_char(struct tty *tty, uint8_t c)
{
	if (ISCNTRL(c) && !ISSPACE(c) && L_ECHOCTL(tty)) {
		opost(tty, '^');
		opost(tty, c + 64);
	} else {
		opost(tty, c);
	}
}

/*
 * Cook input characters.
 */
void tty_do_cook(struct tty *tty)
{
	int c;

	for (;;) {
		/* check space */
		if (tty_queue_full(&tty->cooked_queue))
			break;

		/* get next input character */
		c = tty_queue_getc(&tty->read_queue);
		if (c < 0)
			break;

		/* convert to ascii */
		if (I_ISTRIP(tty))
			c = TOASCII(c);

		/* lower case */
		if (I_IUCLC(tty) && ISUPPER(c))
			c = TOLOWER(c);

		/* handle carriage return and new line */
		if (c == '\r') {
			/* ignore carriage return */
			if (I_IGNCR(tty))
				continue;

			/* carriage return = new line */
			if (I_ICRNL(tty))
				c = '\n';
		} else if (c == '\n' && I_INLCR(tty)) {
			c = '\r';
		}

		/* erase a character */
		if (L_CANON(tty) && c == tty->termios.c_cc[VERASE]) {
			eraser(tty);
			continue;
		}

		/* handle signals */
		if (L_ISIG(tty)) {
			if (c == tty->termios.c_cc[VINTR]) {
				kill_pg(tty->pgrp, SIGINT, 1);
				continue;
			}

			if (c == tty->termios.c_cc[VQUIT]) {
				kill_pg(tty->pgrp, SIGQUIT, 1);
				continue;
			}

			if (c == tty->termios.c_cc[VSUSP]) {
				kill_pg(tty->pgrp, SIGTSTP, 1);
				continue;
			}
		}

		/* echo = put character on write queue */
		if (L_ECHO(tty) && !tty_queue_full(&tty->write_queue))
			echo_char(tty, c);

		/* put character in cooked queue */
		tty_queue_putc(&tty->cooked_queue, c);

		/* update canon data */
		if (L_CANON(tty) && c == '\n') {
			tty->canon_head = tty->cooked_queue.head;
			tty->canon_data++;
		}
	}

	/* flush write queue */
	if (!tty_queue_empty(&tty->write_queue))
		tty->driver->write(tty);

	/* wake up eventual process */
	if (L_CANON(tty) ? tty->canon_data : !tty_queue_empty(&tty->cooked_queue))
		wake_up(&tty->wait);
}

/*
 * Write to TTY.
 */
static int __tty_write(struct file *filp, const char *buf, size_t count, off_t *ppos)
{
	struct tty *tty;
	size_t i = 0;
	int ret = 0;

	/* check position */
	if (ppos != &filp->f_pos)
		return -ESPIPE;

	/* check count */
	if (!count)
		return 0;

	/* get tty */
	tty = filp->f_private;
	if (!tty)
		return -EINVAL;

	/* write not implemented */
	if (!tty->driver->write)
		return -EINVAL;

	for (;;) {
		/* flush pending characters */
		tty->driver->write(tty);

		/* post characters */
		for (; i < count; i++) {
			if (opost(tty, buf[i]) < 0)
				break;

			tty->driver->write(tty);
		}

		/* all characters written */
		if (i == count)
			break;

		/* non blocking : return */
		if (filp->f_flags & O_NONBLOCK) {
			ret = -EAGAIN;
			break;
		}

		/* signal received */
		if (signal_pending(current)) {
			ret = -ERESTARTSYS;
			break;
		}

		/* wait for data */
		sleep_on(&tty->wait);
	}

	return i ? (int) i : ret;
}

/*
 * Set tty's session.
 */
static int tiocsctty(struct tty *tty)
{
	struct list_head *pos;
	struct task *task;

	/* nothing to do */
	if (current->leader && current->session == tty->session)
		return 0;

	/* check permissions */
	if (!current->leader || current->tty)
		return -EPERM;

	/* this tty is already the controlling tty for another session group */
	if (tty->session > 0) {
		list_for_each(pos, &tasks_list) {
			task = list_entry(pos, struct task, list);
			if (task->tty == tty)
				task->tty = NULL;
		}
	}

	/* set session and pgrp */
	current->tty = tty;
	tty->session = current->session;
	tty->pgrp = current->pgrp;

	return 0;
}

/*
 * Flush tty input.
 */
static void tty_flush_input(struct tty *tty)
{
	tty->read_queue.head = tty->read_queue.tail = 0;
	tty->cooked_queue.head = tty->cooked_queue.tail = 0;
	tty->canon_data = tty->canon_head = 0;

	if (tty->link) {
		tty->link->write_queue.head = tty->link->write_queue.tail = 0;
		wake_up(&tty->link->wait);
	}
}

/*
 * Flush tty output.
 */
static void tty_flush_output(struct tty *tty)
{
	tty->write_queue.head = tty->write_queue.tail = 0;
	wake_up(&tty->wait);

	if (tty->link) {
		tty->link->read_queue.head = tty->link->read_queue.tail = 0;
		tty->link->cooked_queue.head = tty->link->cooked_queue.tail = 0;
		tty->link->canon_data = tty->link->canon_head = 0;
	}
}

/*
 * Disassociate current task tty.
 */
void disassociate_ctty()
{
	struct tty *tty = current->tty;
	struct list_head *pos;
	struct task *task;

	if (!tty)
		return;

	/* tty is shared with keyboard bottom half */
	start_bh_atomic();

	/* send SIGHUP/SIGCONT to fg process group */
	if (tty->pgrp > 0) {
		kill_pg(tty->pgrp, SIGHUP, 1);
		kill_pg(tty->pgrp, SIGCONT, 1);
	}

	/* clear tty */
	tty->session = 0;
	tty->pgrp = -1;

	/* clear tty for all processes in the session group */
	list_for_each(pos, &tasks_list) {
		task = list_entry(pos, struct task, list);
		if (task->session == current->session)
			task->tty = NULL;
	}

	end_bh_atomic();
}

/*
 * Resize a tty.
 */
static void tty_resize(struct tty *tty, struct winsize *ws)
{
	/* same size */
	if (memcmp(&tty->winsize, ws, sizeof(struct winsize)) == 0)
		return;

	/* set new size and warn foreground processes */
	tty->winsize = *ws;
	kill_pg(tty->pgrp, SIGWINCH, 1);
}

/*
 * TTY ioctl.
 */
static int __tty_ioctl(struct inode *inode, struct file *filp, int request, unsigned long arg)
{
	struct winsize ws;
	struct tty *tty;
	int ret;

	UNUSED(inode);

	/* get tty */
	tty = filp->f_private;
	if (!tty)
		return -EINVAL;

	switch (request) {
		case TCGETS:
			memcpy((struct termios *) arg, &tty->termios, sizeof(struct termios));
			break;
		case TCSETS:
		case TCSETSW:
		case TCSETSF:
			memcpy(&tty->termios, (struct termios *) arg, sizeof(struct termios));
			tty->canon_data = tty->canon_head = 0;
			break;
		case TIOCGWINSZ:
			memcpy((struct winsize *) arg, &tty->winsize, sizeof(struct winsize));
			break;
		case TIOCSWINSZ:
			if (copy_from_user(&ws, (struct winsize *) arg, sizeof(struct winsize)))
				return -EFAULT;

			/* master and slave ptys have the same size */
			tty_resize(tty, &ws);
			if (tty->link)
				tty_resize(tty->link, &ws);
			break;
		case TIOCGPGRP:
			*((pid_t *) arg) = tty->pgrp;
			break;
		case TIOCSPGRP:
			if (current->session != tty->session)
				return -ENOTTY;

			tty->pgrp = *((pid_t *) arg);
			break;
		case TIOCGSID:
			*((pid_t *) arg) = tty->session;
			break;
		case TIOCSCTTY:
			return tiocsctty(tty);
		case TIOCGLCKTRMIOS:
		case TIOCSLCKTRMIOS:
			break;
		case TCFLSH:
			switch (arg) {
				case TCIFLUSH:
				 	tty_flush_input(tty);
					break;
				case TCOFLUSH:
				 	tty_flush_output(tty);
					break;
				case TCIOFLUSH:
				 	tty_flush_input(tty);
				 	tty_flush_output(tty);
					break;
				default:
					return -EINVAL;
			}

			break;
		case TIOCNOTTY:
			if (current->tty != tty)
				return -ENOTTY;
			if (current->leader)
				disassociate_ctty();

			current->tty = NULL;
			return 0;
		case TIOCPKT:
			if (tty->device != DEV_PTMX)
				return -ENOTTY;

			tty->packet = *((int *) arg) ? 1 : 0;
			return 0;
		default:
			if (tty->driver->ioctl) {
				ret = tty->driver->ioctl(tty, request, arg);
				if (ret != -ENOIOCTLCMD)
					return ret;
			}

			printk("Unknown ioctl request (0x%x) on device 0x%x\n", request, (int) filp->f_dentry->d_inode->i_rdev);
			break;
	}

	return 0;
}

/*
 * Poll a tty.
 */
static int __tty_poll(struct file *filp, struct poll_table *wait)
{
	struct tty *tty;
	int mask = 0;

	/* get tty */
	tty = filp->f_private;
	if (!tty)
		return -EINVAL;

	/* check if there is some characters to read */
	if (tty_input_available(tty))
		mask |= POLLIN;

	/* check if there is some characters to write */
	if (!tty_queue_full(&tty->write_queue))
		mask |= POLLOUT;

	/* other tty closed */
	if (test_bit(&tty->flags, TTY_OTHER_CLOSED))
		mask |= POLLHUP;

	/* add wait queue to poll table */
	poll_wait(&tty->wait, wait);

	return mask;
}

/*
 * Init a tty.
 */
void tty_init_dev(struct tty *tty, dev_t device, struct tty_driver *driver)
{
	memset(tty, 0, sizeof(struct tty));
	tty->driver = driver;
	tty->device = device;
	init_waitqueue_head(&tty->wait);

	/* init termios */
	tty->termios = driver->termios;
}

/*
 * Open a tty.
 */
static int tty_open(struct inode *inode, struct file *filp)
{
	int ret;

	start_bh_atomic();
	ret = __tty_open(inode, filp);
	end_bh_atomic();

	return ret;
}

/*
 * Release a tty.
 */
static int tty_release(struct inode *inode, struct file *filp)
{
	int ret;

	start_bh_atomic();
	ret = __tty_release(inode, filp);
	end_bh_atomic();

	return ret;
}

/*
 * Read a tty.
 */
static int tty_read(struct file *filp, char *buf, size_t n, off_t *ppos)
{
	int ret;

	start_bh_atomic();
	ret = __tty_read(filp, buf, n, ppos);
	end_bh_atomic();

	return ret;
}

/*
 * Write to a tty.
 */
static int tty_write(struct file *filp, const char *buf, size_t count, off_t *ppos)
{
	int ret;

	start_bh_atomic();
	ret = __tty_write(filp, buf, count, ppos);
	end_bh_atomic();

	return ret;
}

/*
 * Poll a tty.
 */
static int tty_poll(struct file *filp, struct poll_table *wait)
{
	int ret;

	start_bh_atomic();
	ret = __tty_poll(filp, wait);
	end_bh_atomic();

	return ret;
}

/*
 * Tty ioctl.
 */
int tty_ioctl(struct inode *inode, struct file *filp, int request, unsigned long arg)
{
	int ret;

	start_bh_atomic();
	ret = __tty_ioctl(inode, filp, request, arg);
	end_bh_atomic();

	return ret;
}

/*
 * Tty file operations.
 */
static struct file_operations tty_fops = {
	.open		= tty_open,
	.release	= tty_release,
	.read		= tty_read,
	.write		= tty_write,
	.poll		= tty_poll,
	.ioctl		= tty_ioctl,
};

/*
 * Init TTYs.
 */
int init_tty(struct multiboot_tag_framebuffer *tag_fb)
{
	int ret;

	/* register tty device */
	ret = register_chrdev(DEV_TTY_MAJOR, "tty", &tty_fops);
	if (ret)
		return ret;

	/* register auxiliary tty device */
	ret = register_chrdev(DEV_TTYAUX_MAJOR, "ttyaux", &tty_fops);
	if (ret)
		return ret;

	/* reset ttys */
	memset(tty_table, 0, sizeof(struct tty) * NR_TTYS);

	/* init ptys */
	ret = init_pty(&tty_fops);
	if (ret)
		return ret;

	/* init consoles */
	ret = init_console(tag_fb);
	if (ret)
		return ret;

	return 0;
}
