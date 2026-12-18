#include <fs/fs.h>
#include <net/sock.h>
#include <proc/sched.h>
#include <net/inet/net.h>
#include <sys/syscall.h>
#include <x86/uaccess.h>
#include <proc/softirq.h>
#include <stdio.h>
#include <stderr.h>
#include <string.h>
#include <fcntl.h>
#include <uio.h>

#define MAX_SOCK_ADDR		128

/* global variables */
struct net_proto_family *net_families[NPROTO];
struct file_operations socket_fops;

/*
 * Allocate a socket.
 */
static struct socket *sock_alloc()
{
	struct inode *inode;
	struct socket *sock;

	/* get an empty inode */
	inode = get_empty_inode(NULL);
	if (!inode)
		return NULL;

	/* set inode */
	inode->i_mode = S_IFSOCK;
	inode->i_sock = 1;
	inode->i_uid = current->fsuid;
	inode->i_gid = current->fsgid;

	/* set socket */
	sock = &inode->u.socket_i;
	memset(sock, 0, sizeof(struct socket));
	sock->state = SS_UNCONNECTED;
	sock->inode = inode;
	init_waitqueue_head(&sock->wait);

	return sock;
}

/*
 * Release a socket.
 */
void sock_release(struct socket *sock)
{
	/* set state */
	if (sock->state != SS_UNCONNECTED)
		sock->state = SS_DISCONNECTING;

	/* release socket */
	if (sock->ops && sock->ops->release) {
		start_bh_atomic();
		sock->ops->release(sock);
		end_bh_atomic();
	}

	/* release inode */
	sock->file = NULL;
	iput(sock->inode);
}

/*
 * Map a socket to a file.
 */
struct file *sock_get_file(struct socket *sock)
{
	struct inode *inode = sock->inode;
	struct dentry *dentry;
	struct file *filp;

	/* get a new empty file */
	filp = get_empty_filp();
	if (!filp)
		return ERR_PTR(-EMFILE);

	/* allocate a dentry */
	dentry = d_alloc_root(inode);
	if (!dentry) {
		close_fp(filp, NULL);
		return ERR_PTR(-ENOMEM);
	}

	/* set file */
	filp->f_mode = 3;
	filp->f_flags = O_RDWR;
	filp->f_pos = 0;
	filp->f_count = 1;
	filp->f_dentry = dentry;
	filp->f_op = &socket_fops;
	inode->i_count++;

	return filp;
}

/*
 * Get a file slot.
 */
static int get_fd(struct socket *sock)
{
	struct file *filp;
	int fd;

	/* get a file */
	filp = sock_get_file(sock);
	if (IS_ERR(filp))
		return PTR_ERR(filp);

	/* get a file slot */
	fd = get_unused_fd();
	if (fd < 0) {
		filp->f_op = NULL;
		fput(filp);
		return fd;
	}

	/* install file */
	current->files->filp[fd] = filp;
	FD_CLR(fd, &current->files->close_on_exec);

	return fd;
}

/*
 * Find socket on a file descriptor.
 */
static struct socket *sockfd_lookup(int fd, int *err)
{
	struct inode *inode;
	struct socket *sock;
	struct file *filp;

	/* get file */
	filp = fget(fd);
	if (!filp) {
		*err = -EBADF;
		return NULL;
	}

	/* get inode */
	inode = filp->f_dentry->d_inode;

	/* get socket */
	if (!inode || !inode->i_sock) {
		*err = -ENOTSOCK;
		fput(filp);
		return NULL;
	}

	/* get socket */
	sock = &inode->u.socket_i;

	/* check socket file */
	if (sock->file != filp) {
		printk("sockfd_lookup: socket file changed\n");
		sock->file = filp;
	}

	return sock;
}

/*
 * Release a socket file.
 */
static void sockfd_put(struct socket *sock)
{
	fput(sock->file);
}

/*
 * Send a message.
 */
static int sock_sendmsg(struct socket *sock, struct msghdr *msg, size_t len)
{
	struct scm_cookie scm;
	int ret;

	/* send message not implemented */
	if (!sock->ops || !sock->ops->sendmsg)
		return -EINVAL;

	/* prepare cookie */
	ret = scm_send(msg, &scm);
	if (ret < 0)
		return ret;

	/* send message */
	start_bh_atomic();
	ret = sock->ops->sendmsg(sock, msg, len, &scm);
	end_bh_atomic();

	/* release files */
	scm_destroy(&scm);

	return ret;
}

/*
 * Receive a message.
 */
static int sock_recvmsg(struct socket *sock, struct msghdr *msg, size_t len)
{
	int ret, flags = msg->msg_flags;
	struct scm_cookie scm = { 0 };

	/* receive message not implemented */
	if (!sock->ops || !sock->ops->recvmsg)
		return -EINVAL;

	/* receive message */
	start_bh_atomic();
	ret =  sock->ops->recvmsg(sock, msg, len, &scm);
	end_bh_atomic();

	/* give received files to current process */
	scm_recv(msg, &scm, flags);

	return ret;
}
/*
 * Close a socket.
 */
static int sock_close(struct inode *inode, struct file *filp)
{
	UNUSED(filp);

	/* check inode */
	if (!inode)
		return 0;

	/* release socket */
	sock_release(&inode->u.socket_i);

	return 0;
}

/*
 * Poll on a socket.
 */
static int sock_poll(struct file *filp, struct poll_table *wait)
{
	struct socket *sock;
	int mask = 0;

	/* get socket */
	sock = &filp->f_dentry->d_inode->u.socket_i;
	if (!sock)
		return -EINVAL;

	/* check if there is a message in the queue */
	if (sock->ops && sock->ops->poll) {
		start_bh_atomic();
		mask = sock->ops->poll(sock, wait);
		end_bh_atomic();
	}

	return mask;
}

/*
 * Ioctl on a socket.
 */
static int sock_ioctl(struct inode *inode, struct file *filp, int cmd, unsigned long arg)
{
	struct socket *sock;
	int ret;

	UNUSED(filp);

	/* get socket */
	sock = &inode->u.socket_i;
	if (!sock)
		return -EINVAL;

	/* specific ioctl */
	start_bh_atomic();
	ret = sock->ops->ioctl(sock, cmd, arg);
	end_bh_atomic();
	if (ret != -ENOIOCTLCMD)
		return ret;

	/* generic device ioctl */
	start_bh_atomic();
	ret = dev_ioctl(cmd, (void *) arg);
	end_bh_atomic();

	return ret;
}

/*
 * Socket read.
 */
static int sock_read(struct file *filp, char *buf, size_t len, off_t *ppos)
{
	struct socket *sock;
	struct msghdr msg;
	struct iovec iov;

	/* check position */
	if (ppos != &filp->f_pos)
		return -ESPIPE;

	/* get socket */
	sock = &filp->f_dentry->d_inode->u.socket_i;
	if (!sock)
		return -EINVAL;

	/* build message */
	memset(&msg, 0, sizeof(struct msghdr));
	msg.msg_iov = &iov;
	msg.msg_iovlen = 1;
	msg.msg_flags = filp->f_flags & O_NONBLOCK ? MSG_DONTWAIT : 0;
	iov.iov_base = buf;
	iov.iov_len = len;

	return sock_recvmsg(sock, &msg, len);
}

/*
 * Socket write.
 */
static int sock_write(struct file *filp, const char *buf, size_t len, off_t *ppos)
{
	struct socket *sock;
	struct msghdr msg;
	struct iovec iov;

	/* check position */
	if (ppos != &filp->f_pos)
		return -ESPIPE;

	/* get socket */
	sock = &filp->f_dentry->d_inode->u.socket_i;
	if (!sock)
		return -EINVAL;

	/* build message */
	memset(&msg, 0, sizeof(struct msghdr));
	msg.msg_iov = &iov;
	msg.msg_iovlen = 1;
	msg.msg_flags = filp->f_flags & O_NONBLOCK ? MSG_DONTWAIT : 0;
	iov.iov_base = (char *) buf;
	iov.iov_len = len;

	return sock_sendmsg(sock, &msg, len);
}

/*
 * Read/write vectors.
 */
int sock_readv_writev(int type, struct file *filp, const struct iovec *iov, int iovcnt, size_t len)
{
	struct socket *sock;
	struct msghdr msg;

	/* get socket */
	sock = &filp->f_dentry->d_inode->u.socket_i;
	if (!sock)
		return -EINVAL;

	/* build message */
	memset(&msg, 0, sizeof(struct msghdr));
	msg.msg_iov = (struct iovec *) iov;
	msg.msg_iovlen = iovcnt;
	msg.msg_flags = filp->f_flags & O_NONBLOCK ? MSG_DONTWAIT : 0;

	/* write or read */
	if (type == WRITE)
		return sock_sendmsg(sock, &msg, len);
	return sock_recvmsg(sock, &msg, len);
}

/*
 * Socket fcntl.
 */
int sock_fcntl(struct file *filp, int cmd, unsigned long arg)
{
	struct socket *sock;

	/* get socket */
	sock = &filp->f_dentry->d_inode->u.socket_i;
	if (!sock)
		return -EINVAL;

	switch (cmd) {
		case F_SETOWN:
			if (current->pgrp != (pid_t) -arg && current->pid != (pid_t) arg)
				return -EPERM;
			sock->sk->proc = arg;
			return 0;
		case F_GETOWN:
			return sock->sk->proc;
		default:
			return -EINVAL;
	}
}

/*
 * Socket file operations.
 */
struct file_operations socket_fops = {
	.read		= sock_read,
	.write		= sock_write,
	.poll		= sock_poll,
	.ioctl		= sock_ioctl,
	.release	= sock_close,
};

/*
 * Create a socket.
 */
int sock_create(int family, int type, int protocol, struct socket **res)
{
	struct socket *sock;
	int ret;

	/* check protocol */
	if (family < 0 || family >= NPROTO || !net_families[family])
		return -EAFNOSUPPORT;

	/* check type */
	type &= SOCK_TYPE_MASK;
	if ((type != SOCK_STREAM && type != SOCK_DGRAM && type != SOCK_RAW) || protocol < 0)
		return -EINVAL;

	/* allocate a socket */
	sock = sock_alloc();
	if (!sock)
		return -ENFILE;

	/* set socket */
	sock->family = family;
	sock->type = type;

	/* create socket */
	start_bh_atomic();
	ret = net_families[family]->create(sock, protocol);
	end_bh_atomic();
	if (ret) {
		sock_release(sock);
		return ret;
	}

	*res = sock;
	return 0;
}

/*
 * Create a socket.
 */
long sys_socket(int domain, int type, int protocol)
{
	struct socket *sock;
	int ret, fd;

	/* create socket */
	ret = sock_create(domain, type, protocol, &sock);
	if (ret)
		return ret;

	/* get a file slot */
	fd = get_fd(sock);
	if (fd < 0) {
		sock_release(sock);
		return fd;
	}

	/* set socket file */
	sock->file = current->files->filp[fd];

	/* socket flags */
	if (type & SOCK_NONBLOCK)
		sock->file->f_flags |= O_NONBLOCK;
	if (type & SOCK_CLOEXEC)
		FD_SET(fd, &current->files->close_on_exec);

	return fd;
}

/*
 * Copy a socket address from user space.
 */
static int move_addr_to_kernel(const void *uaddr, size_t ulen, void *kaddr)
{
	if (ulen > MAX_SOCK_ADDR)
		return -EINVAL;

	if (ulen && copy_from_user(kaddr, uaddr, ulen))
		return -EFAULT;

	return 0;
}

/*
 * Copy a socket address to user space.
 */
static int move_addr_to_user(const void *kaddr, size_t klen, void *uaddr, socklen_t *ulen)
{
	size_t len;

	if (get_user(len, ulen))
		return -EFAULT;

	if (len > klen)
		len = klen;
	if (len && copy_to_user(uaddr, kaddr, len))
		return -EFAULT;

	return put_user(klen, ulen);
}

/*
 * Bind system call (attach an address to a socket).
 */
long sys_bind(int sockfd, const struct sockaddr *uaddr, socklen_t addrlen)
{
	char address[MAX_SOCK_ADDR];
	struct sockaddr *kaddr = (struct sockaddr *) address;
	struct socket *sock;
	int ret;

	/* copy address from user space */
	ret = move_addr_to_kernel(uaddr, addrlen, address);
	if (ret)
		return ret;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* bind not implemented */
	ret = -EINVAL;
	if (!sock->ops || !sock->ops->bind)
		goto out;

	start_bh_atomic();
	ret = sock->ops->bind(sock, kaddr, addrlen);
	end_bh_atomic();
out:
	sockfd_put(sock);
	return ret;
}

/*
 * Connect system call.
 */
long sys_connect(int sockfd, const struct sockaddr *uaddr, socklen_t addrlen)
{
	char address[MAX_SOCK_ADDR];
	struct sockaddr *kaddr = (struct sockaddr *) address;
	struct socket *sock;
	int ret;

	/* copy address from user space */
	ret = move_addr_to_kernel(uaddr, addrlen, address);
	if (ret)
		return ret;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* connect not implemented */
	ret = -EINVAL;
	if (!sock->ops || !sock->ops->connect)
		goto out;

	start_bh_atomic();
	ret = sock->ops->connect(sock, kaddr, addrlen, sock->file->f_flags);
	end_bh_atomic();
out:
	sockfd_put(sock);
	return ret;
}

/*
 * Listen system call.
 */
long sys_listen(int sockfd, int backlog)
{
	struct socket *sock;
	int ret;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* listen not implemented */
	ret = -EINVAL;
	if (!sock->ops || !sock->ops->listen)
		goto out;

	start_bh_atomic();
	ret = sock->ops->listen(sock, backlog);
	end_bh_atomic();
out:
	sockfd_put(sock);
	return ret;
}

/*
 * Accept system call.
 */
long sys_accept(int sockfd, struct sockaddr *uaddr, socklen_t *addrlen)
{
	struct socket *sock, *new_sock;
	char address[MAX_SOCK_ADDR];
	size_t len;
	int ret, r;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		goto out;

restart:
	/* allocate a new socket */
	ret = -EMFILE;
	new_sock = sock_alloc();
	if (!new_sock)
		goto out_put;

	/* duplicate socket */
	new_sock->type = sock->type;
	new_sock->ops = sock->ops;
	start_bh_atomic();
	ret = sock->ops->dup(new_sock, sock);
	end_bh_atomic();
	if (ret < 0)
		goto out_release;

	/* accept not implemented */
	ret = -EINVAL;
	if (!new_sock->ops || !new_sock->ops->accept)
		goto out_release;

	/* call accept protocol */
	start_bh_atomic();
	ret = new_sock->ops->accept(sock, new_sock, sock->file->f_flags);
	end_bh_atomic();
	if (ret < 0)
		goto out_release;

	/* get a file slot */
	ret = get_fd(new_sock);
	if (ret < 0)
		goto out_release;

	/* set socket file */
	new_sock->file = current->files->filp[ret];

	/* get address */
	if (uaddr) {
		len = MAX_SOCK_ADDR;
		start_bh_atomic();
		r = new_sock->ops->getname(new_sock, (struct sockaddr *) address, &len, 1);
		end_bh_atomic();
		if (r < 0) {
			sys_close(ret);
			goto restart;
		}

		/* copy address to user space */
		if (move_addr_to_user(address, len, uaddr, addrlen)) {
			sys_close(ret);
			ret = -EFAULT;
		}
	}
out_put:
	sockfd_put(sock);
out:
	return ret;
out_release:
	sock_release(new_sock);
	goto out_put;
}

/*
 * Send system call.
 */
long sys_send(int sockfd, const void *buf, size_t len, int flags)
{
	return sys_sendto(sockfd, buf, len, flags, NULL, 0);
}

/*
 * Send to system call.
 */
long sys_sendto(int sockfd, const void *buf, size_t len, int flags, const struct sockaddr *dest_addr, socklen_t addrlen)
{
	char address[MAX_SOCK_ADDR];
	struct socket *sock;
	struct iovec iovec;
	struct msghdr msg;
	int ret;

	/* check user buffer */
	ret = verify_area(VERIFY_READ, buf, len);
	if (ret)
		return ret;

	/* copy destination address from user space */
	if (dest_addr) {
		ret = move_addr_to_kernel(dest_addr, addrlen, address);
		if (ret)
			return ret;
	}

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* build buffer */
	iovec.iov_base = (void *) buf;
	iovec.iov_len = len;

	/* build message */
	msg.msg_name = NULL;
	msg.msg_namelen = addrlen;
	msg.msg_iov = &iovec;
	msg.msg_iovlen = 1;
	msg.msg_control = NULL;
	msg.msg_controllen = 0;
	msg.msg_flags = flags;
	if (dest_addr)
		msg.msg_name = address;

	if (sock->file->f_flags & O_NONBLOCK)
		msg.msg_flags |= MSG_DONTWAIT;

	/* send message */
	ret = sock_sendmsg(sock, &msg, len);

	sockfd_put(sock);
	return ret;
}

/*
 * Send a message system call.
 */
long sys_sendmsg(int sockfd, const struct msghdr *msg, int flags)
{
	char address[MAX_SOCK_ADDR] = { 0 };
	struct iovec iovstack[UIO_FASTIOV];
	struct iovec *iov = iovstack;
	size_t total_len = 0, i;
	struct msghdr msg_sys;
	struct socket *sock;
	int ret;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* copy message to kernel space */
	memcpy(&msg_sys, msg, sizeof(struct msghdr));
	ret = -EINVAL;
	if (msg_sys.msg_iovlen > UIO_MAXIOV)
		goto out;

	/* allocate vectors if needed */
	ret = -ENOMEM;
	if (msg_sys.msg_iovlen > UIO_FASTIOV) {
		iov = (struct iovec *) kmalloc(msg_sys.msg_iovlen * sizeof(struct iovec));
		if (!iov)
			goto out;
	}

	/* copy vectors from user to kernel space */
	memcpy(iov, msg_sys.msg_iov, sizeof(struct iovec) * msg_sys.msg_iovlen);

	/* use kernel vectors */
	msg_sys.msg_iov = iov;

	/* compute total length */
	for (i = 0; i < msg_sys.msg_iovlen; i++)
		total_len += msg_sys.msg_iov[i].iov_len;

	/* copy destination address from user space */
	if (msg_sys.msg_name && msg_sys.msg_namelen) {
		ret = move_addr_to_kernel(msg->msg_name, msg_sys.msg_namelen, address);
		if (ret)
			goto out_free;
		msg_sys.msg_name = address;
	} else {
		msg_sys.msg_name = NULL;
		msg_sys.msg_namelen = 0;
	}

	/* set flags */
	msg_sys.msg_flags = flags;
	if (sock->file->f_flags & O_NONBLOCK)
		msg_sys.msg_flags |= MSG_DONTWAIT;

	/* send message */
	ret = sock_sendmsg(sock, &msg_sys, total_len);
out_free:
	if (iov != iovstack)
		kfree(iov);
out:
	sockfd_put(sock);
	return ret;
}

/*
 * Receive system call.
 */
long sys_recv(int sockfd, void *buf, size_t size, int flags)
{
	return sys_recvfrom(sockfd, buf, size, flags, NULL, NULL);
}

/*
 * Receive from system call.
 */
long sys_recvfrom(int sockfd, const void *buf, size_t len, int flags, struct sockaddr *src_addr, socklen_t *addrlen)
{
	char address[MAX_SOCK_ADDR] = { 0 };
	struct socket *sock;
	struct iovec iovec;
	struct msghdr msg;
	int ret;

	/* check user buffer */
	ret = verify_area(VERIFY_WRITE, buf, len);
	if (ret)
		return ret;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* build buffer */
	iovec.iov_base = (void *) buf;
	iovec.iov_len = len;

	/* build message */
	msg.msg_name = src_addr ? address : NULL;
	msg.msg_namelen = sizeof(struct sockaddr);
	msg.msg_iov = &iovec;
	msg.msg_iovlen = 1;
	msg.msg_control = NULL;
	msg.msg_controllen = 0;
	msg.msg_flags = flags;
	if (sock->file->f_flags & O_NONBLOCK)
		msg.msg_flags |= MSG_DONTWAIT;

	/* receive message */
	ret = sock_recvmsg(sock, &msg, len);

	/* copy source address to user space */
	if (ret >= 0 && src_addr && move_addr_to_user(address, msg.msg_namelen, src_addr, addrlen))
		ret = -EFAULT;

	sockfd_put(sock);
	return ret;
}

/*
 * Receive a message system call.
 */
long sys_recvmsg(int sockfd, struct msghdr *msg, int flags)
{
	char address[MAX_SOCK_ADDR] = { 0 };
	struct iovec iovstack[UIO_FASTIOV];
	struct iovec *iov = iovstack;
	size_t total_len = 0, i;
	struct msghdr msg_sys;
	struct socket *sock;
	int ret;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* copy message to kernel space */
	memcpy(&msg_sys, msg, sizeof(struct msghdr));
	ret = -EINVAL;
	if (msg_sys.msg_iovlen > UIO_MAXIOV)
		goto out;

	/* allocate vectors if needed */
	ret = -ENOMEM;
	if (msg_sys.msg_iovlen > UIO_FASTIOV) {
		iov = (struct iovec *) kmalloc(msg_sys.msg_iovlen * sizeof(struct iovec));
		if (!iov)
			goto out;
	}

	/* copy vectors from user to kernel space */
	memcpy(iov, msg_sys.msg_iov, sizeof(struct iovec) * msg_sys.msg_iovlen);

	/* use kernel vectors */
	msg_sys.msg_iov = iov;

	/* compute total length */
	for (i = 0; i < msg_sys.msg_iovlen; i++)
		total_len += msg_sys.msg_iov[i].iov_len;

	/* get source address in kernel space */
	msg_sys.msg_name = msg->msg_name ? address : NULL;
	msg_sys.msg_namelen = msg->msg_name ? sizeof(struct sockaddr) : 0;

	/* set flags */
	msg_sys.msg_flags = flags & ~(MSG_TRUNC | MSG_CTRUNC);
	if (sock->file->f_flags & O_NONBLOCK)
		msg_sys.msg_flags |= MSG_DONTWAIT;

	/* receive message */
	ret = sock_recvmsg(sock, &msg_sys, total_len);
	if (ret < 0)
		goto out_free;

	/* copy source address to user space */
	if (msg->msg_name && move_addr_to_user(address, msg_sys.msg_namelen, msg->msg_name, &msg->msg_namelen)) {
		ret = -EFAULT;
		goto out_free;
	}

	/* update user message */
	msg->msg_flags = msg_sys.msg_flags & (MSG_TRUNC | MSG_CTRUNC);
	msg->msg_controllen = msg_sys.msg_controllen;
out_free:
	if (iov != iovstack)
		kfree(iov);
out:
	sockfd_put(sock);
	return ret;
}

/*
 * Shutdown system call.
 */
long sys_shutdown(int sockfd, int how)
{
	struct socket *sock;
	int ret;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* shutdown not implemented */
	ret = -EINVAL;
	if (!sock->ops || !sock->ops->shutdown)
		goto out;

	start_bh_atomic();
	ret = sock->ops->shutdown(sock, how);
	end_bh_atomic();
out:
	sockfd_put(sock);
	return ret;
}

/*
 * Get peer name system call.
 */
long sys_getpeername(int sockfd, struct sockaddr *uaddr, socklen_t *addrlen)
{
	char address[MAX_SOCK_ADDR];
	size_t len = MAX_SOCK_ADDR;
	struct socket *sock;
	int ret;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* getpeername not implemented */
	ret = -EINVAL;
	if (!sock->ops || !sock->ops->getname)
		goto out;

	/* get name */
	start_bh_atomic();
	ret = sock->ops->getname(sock, (struct sockaddr *) address, &len, 1);
	end_bh_atomic();
	if (ret)
		goto out;

	/* copy address to user space */
	ret = move_addr_to_user(address, len, uaddr, addrlen);
out:
	sockfd_put(sock);
	return ret;
}

/*
 * Get sock name system call.
 */
long sys_getsockname(int sockfd, struct sockaddr *uaddr, socklen_t *addrlen)
{
	char address[MAX_SOCK_ADDR];
	size_t len = MAX_SOCK_ADDR;
	struct socket *sock;
	int ret;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* getsockname not implemented */
	ret = -EINVAL;
	if (!sock->ops || !sock->ops->getname)
		goto out;

	/* get name */
	start_bh_atomic();
	ret = sock->ops->getname(sock, (struct sockaddr *) address, &len, 0);
	end_bh_atomic();
	if (ret)
		goto out;

	/* copy address to user space */
	ret = move_addr_to_user(address, len, uaddr, addrlen);
out:
	sockfd_put(sock);
	return ret;
}

/*
 * Set a socket timeout.
 */
static int sock_set_timeout(time_t *timeo, int64_t sec, int64_t usec)
{
	/* check time value */
	if (usec < 0 || usec >= 1000000)
		return -EDOM;

	/* null timeout = wait forever, negative timeout = do not wait */
	if (sec < 0)
		*timeo = 0;
	else if ((!sec && !usec) || sec >= MAX_SCHEDULE_TIMEOUT / HZ - 1)
		*timeo = MAX_SCHEDULE_TIMEOUT;
	else
		*timeo = sec_nsec_to_jiffies(sec, usec * 1000);

	return 0;
}

/*
 * Get a socket timeout.
 */
static void sock_get_timeout(time_t timeo, struct timeval *tv)
{
	tv->tv_sec = tv->tv_usec = 0;

	if (timeo != MAX_SCHEDULE_TIMEOUT) {
		tv->tv_sec = timeo / HZ;
		tv->tv_usec = (timeo % HZ) * (1000000L / HZ);
	}
}

/*
 * Get socket options.
 */
static int sock_getsockopt(struct socket *sock, int optname, void *optval, socklen_t *optlen)
{
	union {
		int			val;
		struct old_timeval	otv;
		struct timeval		tv;
	} v;
	struct sock *sk = sock->sk;
	size_t len = sizeof(int);
	struct timeval tv;
	void *res = &v;
	socklen_t ulen;

	/* get user length */
	if (get_user(ulen, optlen))
		return -EFAULT;

	switch (optname) {
		case SO_TYPE:
			v.val = sock->type;
			break;
		case SO_SNDBUF:
			v.val = sk->sndbuf;
			break;
		case SO_RCVTIMEO:
		case SO_SNDTIMEO:
			sock_get_timeout(optname == SO_RCVTIMEO ? sk->rcvtimeo : sk->sndtimeo, &tv);
			v.otv.tv_sec = tv.tv_sec;
			v.otv.tv_usec = tv.tv_usec;
			len = sizeof(struct old_timeval);
			break;
		case SO_RCVTIMEO_NEW:
		case SO_SNDTIMEO_NEW:
			sock_get_timeout(optname == SO_RCVTIMEO_NEW ? sk->rcvtimeo : sk->sndtimeo, &v.tv);
			len = sizeof(struct timeval);
 			break;
		case SO_PEERCRED:
			res = &sk->peercred;
			len = sizeof(struct ucred);
			break;
		case SO_ERROR:
			v.val = -sock_error(sk);
			break;
		default:
			printk("sock_getsockopt(%d) undefined\n", optname);
			return 0;
	}

	/* copy result to user space */
	if (len > ulen)
		len = ulen;
	if (copy_to_user(optval, res, len))
		return -EFAULT;

	return put_user(len, optlen);
}

/*
 * Set socket options.
 */
static int sock_setsockopt(struct socket *sock, int optname, void *optval, socklen_t optlen)
{
	struct sock *sk = sock->sk;
	struct old_timeval otv;
	struct timeval tv;
	int val, valbool;

	/* get value */
	if (optlen < sizeof(int))
		return -EINVAL;

	val = *((int *) optval);
	valbool = val ? 1 : 0;

	/* set option */
	switch (optname) {
		case SO_SNDBUF:
			sk->sndbuf = *((int *) optval);
			break;
		case SO_REUSEADDR:
			sk->reuse = valbool;
			break;
		case SO_RCVTIMEO:
		case SO_SNDTIMEO:
			if (optlen < sizeof(struct old_timeval))
				return -EINVAL;
			if (copy_from_user(&otv, optval, sizeof(struct old_timeval)))
				return -EFAULT;

			return sock_set_timeout(optname == SO_RCVTIMEO ? &sk->rcvtimeo : &sk->sndtimeo, otv.tv_sec, otv.tv_usec);
		case SO_RCVTIMEO_NEW:
		case SO_SNDTIMEO_NEW:
			if (optlen < sizeof(struct timeval))
				return -EINVAL;
			if (copy_from_user(&tv, optval, sizeof(struct timeval)))
				return -EFAULT;

			return sock_set_timeout(optname == SO_RCVTIMEO_NEW ? &sk->rcvtimeo : &sk->sndtimeo, tv.tv_sec, tv.tv_usec);
		default:
			printk("sock_setsockopt(%d) undefined\n", optname);
			break;
	}

	return 0;
}

/*
 * Get socket options system call.
 */
long sys_getsockopt(int sockfd, int level, int optname, void *optval, socklen_t *optlen)
{
	struct socket *sock;
	int ret;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* socket options */
	if (level == SOL_SOCKET) {
		start_bh_atomic();
		ret = sock_getsockopt(sock, optname, optval, optlen);
		end_bh_atomic();
		goto out;
	}

	/* setsockopt not implemented */
	ret = -EINVAL;
	if (!sock->ops || !sock->ops->getsockopt)
		goto out;

	start_bh_atomic();
	ret = sock->ops->getsockopt(sock, level, optname, optval, optlen);
	end_bh_atomic();
out:
	sockfd_put(sock);
	return ret;
}

/*
 * Set socket options system call.
 */
long sys_setsockopt(int sockfd, int level, int optname, void *optval, socklen_t optlen)
{
	struct socket *sock;
	int ret;

	/* find socket */
	sock = sockfd_lookup(sockfd, &ret);
	if (!sock)
		return ret;

	/* socket options */
	if (level == SOL_SOCKET) {
		start_bh_atomic();
		ret = sock_setsockopt(sock, optname, optval, optlen);
		end_bh_atomic();
		goto out;
	}

	/* setsockopt not implemented */
	ret = -EINVAL;
	if (!sock->ops || !sock->ops->setsockopt)
		goto out;

	start_bh_atomic();
	ret = sock->ops->setsockopt(sock, level, optname, optval, optlen);
	end_bh_atomic();
out:
	sockfd_put(sock);
	return ret;
}

/*
 * Create a pair of connected sockets.
 */
long sys_socketpair(int domain, int type, int protocol, int sv[2])
{
	struct socket *sock1, *sock2;
	int fd1, fd2, ret;

	/* create first socket */
	ret = sys_socket(domain, type, protocol);
	if (ret < 0)
		goto out;
	fd1 = ret;

	/* create second socket */
	ret = -EINVAL;
	fd2 = sys_socket(domain, type, protocol);
	if (fd2 < 0)
		goto out_close1;

	/* get first socket */
	sock1 = sockfd_lookup(fd1, &ret);
	if (!sock1)
		goto out_close2;

	/* get second socket */
	sock2 = sockfd_lookup(fd2, &ret);
	if (!sock2)
		goto out_put1;

	/* try to connect the two sockets together */
	start_bh_atomic();
	ret = sock1->ops->socketpair(sock1, sock2);
	end_bh_atomic();
	if (ret < 0)
		goto out_put2;

	/* set results */
	sv[0] = fd1;
	sv[1] = fd2;

out_put2:
	sockfd_put(sock2);
out_put1:
	sockfd_put(sock1);

	if (ret) {
out_close2:
		sys_close(fd2);
out_close1:
		sys_close(fd1);
	}

out:
	return ret;
	goto out_put2;
}

/*
 * Socketcall system call.
 */
long sys_socketcall(int call, unsigned long *uargs)
{
	/* number of arguments of each call */
	static const uint8_t nargs[SYS_RECVMSG + 1] = { 0, 3, 3, 3, 2, 3, 3, 3, 4, 4, 4, 6, 6, 2, 5, 5, 3, 3 };
	unsigned long kargs[6];
	int ret;

	/* check call */
	if (call < 1 || call > SYS_RECVMSG)
		return -EINVAL;

	/* copy arguments from user space */
	if (copy_from_user(kargs, uargs, nargs[call] * sizeof(unsigned long)))
		return -EFAULT;

	switch(call) {
		case SYS_SOCKET:
			ret = sys_socket(kargs[0], kargs[1], kargs[2]);
			break;
		case SYS_BIND:
			ret = sys_bind(kargs[0], (struct sockaddr *) kargs[1], kargs[2]);
			break;
		case SYS_CONNECT:
			ret = sys_connect(kargs[0], (struct sockaddr *) kargs[1], kargs[2]);
			break;
		case SYS_LISTEN:
			ret = sys_listen(kargs[0], kargs[1]);
			break;
		case SYS_ACCEPT:
			ret = sys_accept(kargs[0], (struct sockaddr *) kargs[1], (socklen_t *) kargs[2]);
			break;
		case SYS_GETSOCKNAME:
			ret = sys_getsockname(kargs[0],(struct sockaddr *) kargs[1], (socklen_t *) kargs[2]);
			break;
		case SYS_GETPEERNAME:
			ret = sys_getpeername(kargs[0], (struct sockaddr *) kargs[1], (socklen_t *) kargs[2]);
			break;
		case SYS_SEND:
			ret = sys_send(kargs[0], (void *) kargs[1], kargs[2], kargs[3]);
			break;
		case SYS_SENDTO:
			ret = sys_sendto(kargs[0],(void *) kargs[1], kargs[2], kargs[3], (struct sockaddr *) kargs[4], kargs[5]);
			break;
		case SYS_RECV:
			ret = sys_recv(kargs[0], (void *) kargs[1], kargs[2], kargs[3]);
			break;
		case SYS_RECVFROM:
			ret = sys_recvfrom(kargs[0], (void *) kargs[1], kargs[2], kargs[3], (struct sockaddr *) kargs[4], (socklen_t *) kargs[5]);
			break;
		case SYS_SHUTDOWN:
			ret = sys_shutdown(kargs[0], kargs[1]);
			break;
		case SYS_SETSOCKOPT:
			ret = sys_setsockopt(kargs[0], kargs[1], kargs[2], (char *) kargs[3], kargs[4]);
			break;
		case SYS_GETSOCKOPT:
			ret = sys_getsockopt(kargs[0], kargs[1], kargs[2], (char *) kargs[3], (socklen_t *) kargs[4]);
			break;
		case SYS_SENDMSG:
			ret = sys_sendmsg(kargs[0], (struct msghdr *) kargs[1], kargs[2]);
			break;
		case SYS_RECVMSG:
			ret = sys_recvmsg(kargs[0], (struct msghdr *) kargs[1], kargs[2]);
			break;
		default:
			ret = -EINVAL;
			break;
	}

	return ret;
}

/*
 * Register a procotol family.
 */
int sock_register(struct net_proto_family *ops)
{
	/* check faimily */
	if (ops->family >= NPROTO) {
		printk("sock_register: protocol %d >= NPROTO(%d)\n", ops->family, NPROTO);
		return -ENOBUFS;
	}

	net_families[ops->family] = ops;
	return 0;
}

/*
 * Init protocols.
 */
void init_proto()
{
	unix_proto_init();
	inet_proto_init();
}
