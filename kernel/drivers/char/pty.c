#include <drivers/char/tty.h>
#include <proc/sched.h>
#include <sys/syscall.h>
#include <stdio.h>
#include <stderr.h>
#include <fcntl.h>
#include <dev.h>

#define DEV_PTMX		mkdev(DEV_TTYAUX_MAJOR, 2)

#define PTY_NAME_LEN		64

/* pty table */
static struct pty pty_table[NR_PTYS];

/*
 * Slave pty open.
 */
static int pts_open(struct tty *tty)
{
	if (!tty || !tty->link)
		return -ENODEV;
	if (test_bit(&tty->flags, TTY_OTHER_CLOSED))
		return -EIO;
	if (tty->link->count != 1)
		return -EIO;

	clear_bit(&tty->link->flags, TTY_OTHER_CLOSED);

	/* one more slave opener */
	((struct pty *) tty->driver_data)->p_count++;

	return 0;
}

/*
 * Master/slave pty write.
 */
static ssize_t pty_write(struct tty *tty)
{
	ssize_t count = 0;
	int c;

	/* get characters from write queue */
	for (;;) {
		/* linked tty full : keep characters in write queue */
		if (tty_queue_full(&tty->link->read_queue))
			break;

		/* get next character */
		c = tty_queue_getc(&tty->write_queue);
		if (c < 0)
			break;

		/* write to linked tty */
		tty_queue_putc(&tty->link->read_queue, c);
		count++;
	}

	/* do cook */
	tty_do_cook(tty->link);

	return count;
}

/*
 * Pty close.
 */
static void pty_close(struct tty *tty)
{
	struct pty *pty = tty->driver_data;
	struct list_head *pos;
	struct task *task;

	/* check reference count */
	if (tty->device == DEV_PTMX) {
		if (tty->count > 1)
			printk("master pty_close : count = %d\n", tty->count);
	} else {
		pty->p_count--;

		if (tty->count > 2)
			return;
	}

	/* clear packet mode */
	wake_up(&tty->wait);
	tty->packet = 0;
	if (!tty->link)
		return;

	/* close other tty */
	tty->link->packet = 0;
	wake_up(&tty->link->wait);
	set_bit(&tty->link->flags, TTY_OTHER_CLOSED);

	/* close master pty */
	if (tty->device == DEV_PTMX) {
		/* salve pty closed */
		set_bit(&tty->flags, TTY_OTHER_CLOSED);

		/* unregister device */
		if (pty->de)
			devpts_unregister(pty->de);

		/* update reference count */
		pty->p_count--;

		/* send SIGHUP signal to processes attached to slave pty */
		list_for_each(pos, &tasks_list) {
			task = list_entry(pos, struct task, list);
			if (task->tty == tty->link) {
				send_sig(task, SIGHUP, 1);
				send_sig(task, SIGCONT, 1);
			}
		}
	}
}

/*
 * Slave pty driver.
 */
static struct tty_driver pts_driver = {
	.open		= pts_open,
	.write		= pty_write,
	.close		= pty_close,
};

/*
 * Master pty ioctl.
 */
static int ptm_ioctl(struct tty *tty, int request, unsigned long arg)
{
	struct pty *pty = tty->driver_data;

	switch (request) {
		case TIOCGPTN:
			*((int *) arg) = pty->p_num;
			return 0;
		case TIOCSPTLCK:
			return 0;
		default:
			break;
	}

	return -ENOIOCTLCMD;
}

/*
 * Master pty driver.
 */
static struct tty_driver ptm_driver = {
	.write		= pty_write,
	.ioctl		= ptm_ioctl,
	.close		= pty_close,
};

/*
 * Open PTY master = create a new pty master/slave.
 */
int ptmx_open(struct file *filp)
{
	struct tty *ptm = NULL, *pts = NULL;
	char name[PTY_NAME_LEN];
	int ret, i;

	/* find a free pty */
	for (i = 0; i < NR_PTYS; i++)
		if (pty_table[i].p_count == 0)
			break;

	/* no free pty : exit */
	if (i >= NR_PTYS)
		return -ENOMEM;

	/* create slave pty */
	pts = &tty_table[NR_CONSOLES + i];
	memset(pts, 0, sizeof(struct tty));
	tty_init_dev(pts, mkdev(DEV_PTS_MAJOR, i), &pts_driver);
	pts->count = 1;

	/* create master pty */
	ptm = &tty_table[NR_CONSOLES + NR_PTYS + i];
	memset(ptm, 0, sizeof(struct tty));
	tty_init_dev(ptm, DEV_PTMX, &ptm_driver);
	ptm->count = 1;

	/* reset master termios */
	memset(&ptm->termios, 0, sizeof(struct termios));

	/* create slave pty node */
	sprintf(name, "%d", i);
	pty_table[i].de = devpts_register(name, S_IFCHR | 0660, mkdev(DEV_PTS_MAJOR, i));
	if (!pty_table[i].de) {
		ret = -ENOSPC;
		goto err;
	}

	/* attach pty struct to master/slave */
	ptm->driver_data = &pty_table[i];
	pts->driver_data = &pty_table[i];

	/* set links */
	ptm->link = pts;
	pts->link = ptm;

	/* attach master pty to file */
	filp->f_private = ptm;

	/* update pty reference count */
	pty_table[i].p_count++;

	return 0;
err:
	/* free device */
	if (ptm)
		memset(ptm, 0, sizeof(struct tty));
	if (pts)
		memset(pts, 0, sizeof(struct tty));
	return ret;
}

/*
 * Init ptys.
 */
int init_pty(struct file_operations *fops)
{
	int i;

	/* init termios */
	memset(&pts_driver.termios, 0, sizeof(struct termios));
	pts_driver.termios.c_iflag = ICRNL | IXON;
	pts_driver.termios.c_oflag = OPOST | ONLCR;
	pts_driver.termios.c_cflag = B38400 | CS8 | CREAD | HUPCL;
	pts_driver.termios.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | ECHOKE | IEXTEN;
	memcpy(&pts_driver.termios.c_cc, INIT_C_CC, NCCS);

	/* set pty table */
	for (i = 0; i < NR_PTYS; i++) {
		pty_table[i].p_num = i;
		pty_table[i].p_count = 0;
	}

	/* register pty driver */
	return register_chrdev(DEV_PTS_MAJOR, "pty", fops);
}
