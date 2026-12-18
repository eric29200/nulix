#ifndef _SCM_H_
#define _SCM_H_

#include <stddef.h>

#define SCM_RIGHTS		0x01			/* control message : array of file descriptors */
#define SCM_MAX_FD		253			/* maximum number of file descriptors in a message */

/* control messages are aligned on a long */
#define CMSG_ALIGN(len)		ALIGN_UP((len), sizeof(long))
#define CMSG_HDRLEN		CMSG_ALIGN(sizeof(struct cmsghdr))
#define CMSG_DATA(cmsg)		((void *) (cmsg) + CMSG_HDRLEN)
#define CMSG_SPACE(len)		(CMSG_HDRLEN + CMSG_ALIGN(len))
#define CMSG_LEN(len)		(CMSG_HDRLEN + (len))

struct file;
struct msghdr;

/*
 * Credentials.
 */
struct ucred {
	pid_t			pid;
	uid_t			uid;
	gid_t			gid;
};

/*
 * Control message header.
 */
struct cmsghdr {
	size_t			cmsg_len;
	int			cmsg_level;
	int			cmsg_type;
};

/*
 * Files sent in a message.
 */
struct scm_fp_list {
	size_t			count;
	struct file *		fp[SCM_MAX_FD];
};

/*
 * Cookie.
 */
struct scm_cookie {
	struct ucred		creds;
	struct scm_fp_list *	fp;
};

int scm_send(const struct msghdr *msg, struct scm_cookie *scm);
void scm_recv(struct msghdr *msg, struct scm_cookie *scm, int flags);
void scm_destroy(struct scm_cookie *scm);
struct scm_fp_list *scm_fp_dup(struct scm_fp_list *fpl);
void scm_fp_free(struct scm_fp_list *fpl);

#endif