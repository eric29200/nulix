#ifndef _SOCKET_H_
#define _SOCKET_H_

#include <fs/poll.h>
#include <net/scm.h>
#include <stddef.h>

#define NPROTO			32

/* addresses families */
#define AF_UNIX		 	1
#define AF_INET			2

/* protocol families */
#define PF_UNIX			1
#define PF_INET			2

/* socket types */
#define SOCK_STREAM		1
#define SOCK_DGRAM		2
#define SOCK_RAW		3

/* flags for send/recv */
#define MSG_OOB			1
#define MSG_PEEK		2
#define MSG_CTRUNC		0x08
#define MSG_TRUNC		0x20
#define MSG_DONTWAIT		0x40
#define MSG_WAITALL		0x100
#define MSG_SYN			0x400
#define MSG_NOSIGNAL		0x4000
#define MSG_CMSG_CLOEXEC	0x40000000

/* flags for shutdown */
#define RCV_SHUTDOWN		1
#define SEND_SHUTDOWN		2
#define SHUTDOWN_MASK		3

/* socket options */
#define SOL_SOCKET		1
#define SO_DEBUG		1
#define SO_REUSEADDR		2
#define SO_TYPE			3
#define SO_ERROR		4
#define SO_DONTROUTE		5
#define SO_BROADCAST		6
#define SO_SNDBUF		7
#define SO_RCVBUF		8
#define SO_SNDBUFFORCE		32
#define SO_RCVBUFFORCE		33
#define SO_KEEPALIVE		9
#define SO_OOBINLINE		10
#define SO_NO_CHECK		11
#define SO_PRIORITY		12
#define SO_LINGER		13
#define SO_BSDCOMPAT		14
#define SO_PASSCRED		16
#define SO_PEERCRED		17
#define SO_RCVLOWAT		18
#define SO_SNDLOWAT		19
#define SO_RCVTIMEO		20
#define SO_SNDTIMEO		21
#define SO_RCVTIMEO_NEW		66
#define SO_SNDTIMEO_NEW		67
#define SO_ACCEPTCON		(1 << 16)

/* IP options */
#define IP_TOS			1
#define	IPTOS_LOWDELAY		0x10
#define	IPTOS_THROUGHPUT	0x08
#define	IPTOS_RELIABILITY	0x04
#define IP_TTL			2
#define IP_HDRINCL		3
#define IP_OPTIONS		4

/* system calls */
#define SYS_SOCKET		1
#define SYS_BIND		2
#define SYS_CONNECT		3
#define SYS_LISTEN		4
#define SYS_ACCEPT		5
#define SYS_GETSOCKNAME		6
#define SYS_GETPEERNAME		7
#define SYS_SOCKETPAIR		8
#define SYS_SEND		9
#define SYS_RECV		10
#define SYS_SENDTO		11
#define SYS_RECVFROM		12
#define SYS_SHUTDOWN		13
#define SYS_SETSOCKOPT		14
#define SYS_GETSOCKOPT		15
#define SYS_SENDMSG		16
#define SYS_RECVMSG		17

#define SOCK_TYPE_MASK		0x0F
#define SOCK_NONBLOCK		04000
#define SOCK_CLOEXEC		02000000

#define SOMAXCONN		128

/*
 * Socket address.
 */
struct sockaddr {
	uint16_t		sa_family;
	char			sa_data[14];
};

/*
 * Message header.
 */
struct msghdr {
	void *			msg_name;
	socklen_t		msg_namelen;
	struct iovec *		msg_iov;
	size_t			msg_iovlen;
	void *			msg_control;
	size_t			msg_controllen;
	int			msg_flags;
};

/*
 * Socket state.
 */
typedef enum {
	SS_FREE = 0,
	SS_UNCONNECTED,
	SS_CONNECTING,
	SS_CONNECTED,
	SS_DISCONNECTING,
} socket_state_t;

/*
 * Socket structure.
 */
struct socket {
	uint16_t		family;
	uint16_t		type;
	socket_state_t		state;
	uint32_t		flags;
	struct proto_ops *	ops;
	struct wait_queue_head	wait;
	struct inode *		inode;
	struct file *		file;
	struct sock *		sk;
};

/*
 * Protocol operations.
 */
struct proto_ops {
	int (*dup)(struct socket *, struct socket *);
	int (*release)(struct socket *);
	int (*poll)(struct socket *, struct poll_table *);
	int (*ioctl)(struct socket *, int, unsigned long);
	int (*recvmsg)(struct socket *, struct msghdr *, size_t, struct scm_cookie *);
	int (*sendmsg)(struct socket *, const struct msghdr *, size_t, struct scm_cookie *);
	int (*bind)(struct socket *, const struct sockaddr *, size_t);
	int (*listen)(struct socket *, int);
	int (*accept)(struct socket *, struct socket *, int);
	int (*connect)(struct socket *, const struct sockaddr *, size_t, int);
	int (*shutdown)(struct socket *, int);
	int (*getname)(struct socket *, struct sockaddr *, size_t *, int);
	int (*getsockopt)(struct socket *, int, int, void *, socklen_t *);
	int (*setsockopt)(struct socket *, int, int, void *, size_t);
	int (*socketpair)(struct socket *, struct socket *);
};

/*
 * Protocol family.
 */
struct net_proto_family {
	int			family;
	int			(*create)(struct socket *sock, int protocol);
};

/* protocols init */
void unix_proto_init();
void inet_proto_init();

/* generic functions */
void init_proto();
int sock_register(struct net_proto_family *ops);
int sock_create(int family, int type, int protocol, struct socket **res);
void sock_release(struct socket *sock);
struct file *sock_get_file(struct socket *sock);
int sock_fcntl(struct file *filp, int cmd, unsigned long arg);
int sock_readv_writev(int type, struct file *filp, const struct iovec *iov, int iovcnt, size_t len);

/* socket system calls */
long sys_socket(int domain, int type, int protocol);
long sys_bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
long sys_connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
long sys_listen(int sockfd, int backlog);
long sys_accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
long sys_send(int sockfd, const void * buf, size_t len, int flags);
long sys_sendto(int sockfd, const void *buf, size_t len, int flags, const struct sockaddr *dest_addr, socklen_t addrlen);
long sys_sendmsg(int sockfd, const struct msghdr *msg, int flags);
long sys_recv(int sockfd, void *buf, size_t size, int flags);
long sys_recvfrom(int sockfd, const void *buf, size_t len, int flags, struct sockaddr *src_addr, socklen_t *addrlen);
long sys_recvmsg(int sockfd, struct msghdr *msg, int flags);
long sys_shutdown(int sockfd, int how);
long sys_getpeername(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
long sys_getsockname(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
long sys_getsockopt(int sockfd, int level, int optname, void *optval, socklen_t *optlen);
long sys_setsockopt(int sockfd, int level, int optname, void *optval, socklen_t optlen);
long sys_socketcall(int call, unsigned long *args);
long sys_socketpair(int domain, int type, int protocol, int sv[2]);

#endif
