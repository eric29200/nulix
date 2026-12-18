#include <net/socket.h>
#include <net/sock.h>
#include <fs/fs.h>
#include <mm/mm.h>
#include <x86/uaccess.h>
#include <stderr.h>
#include <string.h>
#include <stdio.h>

/*
 * Release a list of files.
 */
void scm_fp_free(struct scm_fp_list *fpl)
{
	size_t i;

	if (!fpl)
		return;

	for (i = 0; i < fpl->count; i++)
		fput(fpl->fp[i]);

	kfree(fpl);
}

/*
 * Duplicate a list of files.
 */
struct scm_fp_list *scm_fp_dup(struct scm_fp_list *fpl)
{
	struct scm_fp_list *new_fpl;
	size_t i;

	if (!fpl)
		return NULL;

	/* allocate a new list */
	new_fpl = (struct scm_fp_list *) kmalloc(sizeof(struct scm_fp_list));
	if (!new_fpl)
		return NULL;

	/* get a reference on each file */
	memcpy(new_fpl, fpl, sizeof(struct scm_fp_list));
	for (i = 0; i < new_fpl->count; i++)
		new_fpl->fp[i]->f_count++;

	return new_fpl;
}

/*
 * Add files to a cookie.
 */
static int scm_fp_copy(struct scm_cookie *scm, const int *ufds, size_t nr)
{
	struct file *filp;
	size_t i;
	int fd;

	/* allocate list */
	if (!scm->fp) {
		scm->fp = (struct scm_fp_list *) kmalloc(sizeof(struct scm_fp_list));
		if (!scm->fp)
			return -ENOMEM;

		scm->fp->count = 0;
	}

	/* too many files */
	if (nr > SCM_MAX_FD - scm->fp->count)
		return -EINVAL;

	/* get files */
	for (i = 0; i < nr; i++) {
		if (get_user(fd, &ufds[i]))
			return -EFAULT;

		filp = fget(fd);
		if (!filp)
			return -EBADF;

		scm->fp->fp[scm->fp->count++] = filp;
	}

	return 0;
}

/*
 * Prepare cookie.
 */
int scm_send(const struct msghdr *msg, struct scm_cookie *scm)
{
	struct cmsghdr cmsg;
	size_t pos, left;
	void *ucmsg;
	int ret;

	/* set creds */
	memset(scm, 0, sizeof(struct scm_cookie));
	scm->creds.uid = current->uid;
	scm->creds.gid = current->gid;
	scm->creds.pid = current->pid;

	/* parse control messages */
	for (pos = 0; msg->msg_control && pos < msg->msg_controllen; pos += CMSG_ALIGN(cmsg.cmsg_len)) {
		ucmsg = msg->msg_control + pos;
		left = msg->msg_controllen - pos;

		/* get header */
		if (left < sizeof(struct cmsghdr))
			break;
		ret = -EFAULT;
		if (copy_from_user(&cmsg, ucmsg, sizeof(struct cmsghdr)))
			goto err;

		/* check length */
		ret = -EINVAL;
		if (cmsg.cmsg_len < CMSG_HDRLEN || cmsg.cmsg_len > left)
			goto err;

		/* only files can be sent */
		if (cmsg.cmsg_level != SOL_SOCKET || cmsg.cmsg_type != SCM_RIGHTS)
			continue;

		/* get files */
		ret = scm_fp_copy(scm, (int *) CMSG_DATA(ucmsg), (cmsg.cmsg_len - CMSG_HDRLEN) / sizeof(int));
		if (ret)
			goto err;
	}

	return 0;
err:
	scm_destroy(scm);
	return ret;
}

/*
 * Release files of a cookie.
 */
void scm_destroy(struct scm_cookie *scm)
{
	scm_fp_free(scm->fp);
	scm->fp = NULL;
}

/*
 * Give received files to current process (and update control buffer of the message).
 */
void scm_recv(struct msghdr *msg, struct scm_cookie *scm, int flags)
{
	size_t size = msg->msg_control ? msg->msg_controllen : 0, max = 0, len, i;
	struct cmsghdr cmsg;
	int fd, *ufds;

	/* no control message by default */
	msg->msg_controllen = 0;
	if (!scm->fp)
		return;

	/* compute maximum number of files */
	if (size > CMSG_HDRLEN)
		max = (size - CMSG_HDRLEN) / sizeof(int);

	/* install files */
	ufds = (int *) CMSG_DATA(msg->msg_control);
	for (i = 0; i < scm->fp->count && i < max; i++) {
		fd = get_unused_fd();
		if (fd < 0 || put_user(fd, &ufds[i]))
			break;

		current->files->filp[fd] = scm->fp->fp[i];
		current->files->filp[fd]->f_count++;
		if (flags & MSG_CMSG_CLOEXEC)
			FD_SET(fd, &current->files->close_on_exec);
		else
			FD_CLR(fd, &current->files->close_on_exec);
	}

	/* some files are lost */
	if (i < scm->fp->count)
		msg->msg_flags |= MSG_CTRUNC;

	/* write control message header */
	if (i) {
		cmsg.cmsg_len = CMSG_LEN(i * sizeof(int));
		cmsg.cmsg_level = SOL_SOCKET;
		cmsg.cmsg_type = SCM_RIGHTS;

		if (!copy_to_user(msg->msg_control, &cmsg, sizeof(struct cmsghdr))) {
			len = CMSG_SPACE(i * sizeof(int));
			msg->msg_controllen = len < size ? len : size;
		}
	}

	/* release cookie */
	scm_destroy(scm);
}