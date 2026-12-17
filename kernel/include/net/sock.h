#ifndef _SOCK_H_
#define _SOCK_H_

#include <lib/list.h>
#include <proc/timer.h>
#include <net/socket.h>
#include <net/inet/in.h>
#include <net/unix/un.h>
#include <net/sk_buff.h>
#include <net/scm.h>
#include <lib/semaphore.h>
#include <proc/sched.h>
#include <stderr.h>

#define MIN_WRITE_SPACE			2048

/*
 * UNIX options.
 */
struct unix_opt {
	struct unix_address *		addr;
	struct dentry *			dentry;
	struct semaphore		readsem;
};

/*
 * TCP options.
 */
struct tcp_opt {
	uint32_t			iss;			/* initial send sequence */
	uint32_t			snd_nxt;		/* next sequence we send */
	uint32_t			rcv_nxt;		/* what we want to receive next */
};

/*
 * Internal socket.
 */
struct sock {
	uint16_t			family;
	uint16_t			type;
	uint16_t			protocol;
	struct proto *			prot;
	struct socket *			socket;
	uint8_t				state;
	uint8_t				dead;
	int				err;
	off_t				msg_position;
	uint16_t			shutdown;
	size_t				rcvbuf;
	size_t				sndbuf;
	size_t				wmem_alloc;
	uint8_t				reuse;
	int				sock_readers;
	struct ucred 			peercred;
	int				proc;
	struct sock *			pair;
	struct wait_queue_head *	sleep;
	union {
		struct unix_opt		af_unix;
		struct tcp_opt		af_tcp;
	} protinfo;
	uint16_t			num;
	uint32_t			saddr;
	uint32_t			rcv_saddr;
	uint16_t			sport;
	uint32_t			daddr;
	uint16_t			dport;
	uint16_t			ack_backlog;
	uint16_t			max_ack_backlog;
	uint8_t				ip_ttl;
	struct list_head		list;
	struct sk_buff_head		receive_queue;
	int				timeout;
	time_t				rcvtimeo;
	time_t				sndtimeo;
	struct timer_event		timer;
	void				(*state_change)(struct sock *);
	void				(*data_ready)(struct sock *, size_t);
	void				(*destruct)(struct sock *);
};

/*
 * Inet protocol.
 */
struct proto {
	int (*handle)(struct sock *, struct sk_buff *);
	int (*close)(struct sock *);
	int (*recvmsg)(struct sock *, struct msghdr *, size_t);
	int (*sendmsg)(struct sock *, const struct msghdr *, size_t);
	int (*connect)(struct sock *, const struct sockaddr *, size_t);
	struct sock *(*accept)(struct sock *, int);
	int (*poll)(struct socket *, struct poll_table *);
	int (*getsockopt)(struct sock *sock, int, int, void *, socklen_t *);
	int (*setsockopt)(struct sock *sock, int, int, void *, size_t);
};

/* inet protocols */
extern struct proto udp_prot;
extern struct proto icmp_prot;
extern struct proto tcp_prot;
extern struct proto raw_prot;

struct sock *sk_alloc(int family, int zero_it);
void sk_free(struct sock *sk);
void sock_wake_up(struct sock *sk);
int sock_error(struct sock *sk);
void sock_init_data(struct socket *sock, struct sock *sk);
int sock_no_dup(struct socket *newsock, struct socket *oldsock);
int sock_no_listen(struct socket *sock, int backlog);
int sock_no_accept(struct socket *sock, struct socket *sock_new, int flags);
int sock_no_getsockopt(struct socket *sock, int level, int optname, void *optval, socklen_t *optlen);
int sock_no_setsockopt(struct socket *sock, int level, int optname, void *optval, size_t optlen);
int sock_no_socketpair(struct socket *sock1, struct socket *sock2);

struct sk_buff *sock_wmalloc(struct sock *sk, size_t size, int force);
struct sk_buff *sock_alloc_send_skb(struct sock *sk, size_t len, int nonblock, int *err);
struct sk_buff *skb_recv_datagram(struct sock *sk, int flags, int noblock, int *err);
void skb_copy_datagram_iovec(struct sk_buff *skb, int offset, struct iovec *to, size_t size);
int datagram_connect(struct sock *sk, const struct sockaddr *addr, size_t addrlen);
int datagram_poll(struct socket *sock, struct poll_table *wait);

/*
 * Get receive timeout.
 */
static inline time_t sock_rcvtimeo(struct sock *sk, int noblock)
{
	return noblock ? 0 : sk->rcvtimeo;
}

/*
 * Get send timeout.
 */
static inline time_t sock_sndtimeo(struct sock *sk, int noblock)
{
	return noblock ? 0 : sk->sndtimeo;
}

/*
 * Get error code of an interrupted system call.
 */
static inline int sock_intr_errno(time_t timeo)
{
	return timeo == MAX_SCHEDULE_TIMEOUT ? -ERESTARTSYS : -EINTR;
}

/*
 * Get write space of a socket.
 */
static inline size_t sock_wspace(struct sock *sk)
{
	int res = 0;

	if (!(sk->shutdown & SEND_SHUTDOWN)) {
		res = sk->sndbuf - sk->wmem_alloc;
		if (res < 0)
			res = 0;
	}

	return res;
}

#endif
