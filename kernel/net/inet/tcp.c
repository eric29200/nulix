#include <net/sock.h>
#include <net/inet/tcp.h>
#include <net/inet/net.h>
#include <net/inet/ethernet.h>
#include <net/inet/route.h>
#include <proc/sched.h>
#include <fcntl.h>
#include <stderr.h>
#include <stdio.h>
#include <math.h>
#include <uio.h>

/*
 * TCP fake header.
 */
struct tcp_fake_header {
	struct tcp_header	th;
	uint32_t		saddr;
	uint32_t		daddr;
	struct iovec *		iov;
};

/*
 * Receive/decode a TCP packet.
 */
void tcp_receive(struct sk_buff *skb)
{
	/* decode TCP header */
	skb->h.tcp_header = (struct tcp_header *) skb->data;
	skb_pull(skb, sizeof(struct tcp_header));
}

/*
 * Handle a TCP packet.
 */
static int tcp_handle(struct sock *sk, struct sk_buff *skb)
{
	struct tcp_header *th = skb->h.tcp_header;

	/* check protocol, destination and source */
	if (sk->protocol != skb->nh.ip_header->protocol
		|| sk->sport != th->dst_port
		|| (sk->dport && sk->dport != th->src_port))
		return -EINVAL;

	/* decode TCP header */
	TCP_SKB_CB(skb)->seq = ntohl(th->seq);
	TCP_SKB_CB(skb)->end_seq = TCP_SKB_CB(skb)->seq + th->syn + th->fin + tcp_data_length(skb);
	TCP_SKB_CB(skb)->ack_seq = ntohl(th->ack_seq);

	/* process socket buffer */
	return tcp_rcv(sk, skb);
}

/*
 * Poll on TCP socket.
 */
static int tcp_poll(struct socket *sock, struct poll_table *wait)
{
	struct sock *sk = sock->sk;
	int mask = 0;

	/* add wait queue to poll table */
	poll_wait(sk->sleep, wait);

	/* exceptional events ? */
	if (sk->err)
		mask = POLLERR;
	if (sk->shutdown & RCV_SHUTDOWN)
		mask |= POLLHUP;

	/* connected ? */
	if ((1 << sk->state) & ~(TCPF_SYN_SENT | TCPF_SYN_RECV)) {
		/* readable ? */
		if (!skb_queue_empty(&sk->receive_queue))
			mask |= POLLIN | POLLRDNORM;

		/* writable ? */
		if (!(sk->shutdown & SEND_SHUTDOWN) && sock_wspace(sk) >= MIN_WRITE_SPACE)
			mask |= POLLOUT | POLLWRNORM;
	}

	return mask;
}

/*
 * Receive a TCP message.
 */
static int tcp_recvmsg(struct sock *sk, struct msghdr *msg, size_t size)
{
	struct sockaddr_in *addr_in = (struct sockaddr_in *) msg->msg_name;
	time_t timeo = sock_rcvtimeo(sk, msg->msg_flags & MSG_DONTWAIT);
	size_t len, n, i, count = 0;
	struct sk_buff *skb;
	void *buf;

	/* unused size */
	UNUSED(size);

	/* sleep until we receive a packet */
	for (;;) {
		/* dead socket */
		if (sk->dead)
			return -ENOTCONN;

		/* signal received : restart system call */
		if (signal_pending(current))
			return sock_intr_errno(timeo);

		/* message received : break */
		if (!skb_queue_empty(&sk->receive_queue))
			break;

		/* socket shutdown */
		if (sk->state == TCP_CLOSE_WAIT || (sk->shutdown & RCV_SHUTDOWN))
			return 0;

		/* non blocking or timeout */
		if (!timeo)
			return -EAGAIN;

		/* sleep */
		timeo = sleep_on_timeout(sk->sleep, timeo);
	}

	/* get first message */
	skb = skb_dequeue(&sk->receive_queue);

	/* get message */
	buf = tcp_data(skb) + sk->msg_position;
	len = tcp_data_length(skb) - sk->msg_position;

	/* copy message */
	for (i = 0; i < msg->msg_iovlen && len > 0; i++) {
		n = len > msg->msg_iov[i].iov_len ? msg->msg_iov[i].iov_len : len;
		memcpy(msg->msg_iov[i].iov_base, buf, n);
		count += n;
		len -= n;
		buf += n;
	}

	/* set source address */
	if (addr_in) {
		addr_in->sin_family = AF_INET;
		addr_in->sin_port = skb->h.tcp_header->src_port;
		addr_in->sin_addr = skb->nh.ip_header->src_addr;
	}

	/* free message or requeue it */
	if (!(msg->msg_flags & MSG_PEEK)) {
		if (len > 0) {
			sk->msg_position += count;
			skb_queue_head(&sk->receive_queue, skb);
		} else {
			sk->msg_position = 0;
			skb_free(skb);
		}
	} else {
		skb_queue_head(&sk->receive_queue, skb);
	}


	return count;
}

/*
 * Send a TCP message.
 */
static int tcp_sendmsg(struct sock *sk, const struct msghdr *msg, size_t size)
{
	time_t timeo = sock_sndtimeo(sk, msg->msg_flags & MSG_DONTWAIT);
	int ret;

	/* sleep until connected */
	for (;;) {
		/* dead socket */
		if (sk->dead)
			return -ENOTCONN;

		/* signal received : restart system call */
		if (signal_pending(current))
			return sock_intr_errno(timeo);

		/* connected : break */
		if (tcp_connected(sk->state))
			break;

		/* non blocking or timeout */
		if (!timeo)
			return -EAGAIN;

		/* sleep */
		timeo = sleep_on_timeout(sk->sleep, timeo);
	}

	/* send message */
	ret = tcp_send_skb(sk, msg->msg_iov, size, TCPCB_FLAG_ACK);
	if (ret)
		return ret;

	return size;
}

/*
 * Create a TCP connection.
 */
static int tcp_connect(struct sock *sk, const struct sockaddr *addr, size_t addrlen)
{
	struct sockaddr_in *addr_in = (struct sockaddr_in *) addr;
	struct tcp_opt *tp = &sk->protinfo.af_tcp;
	struct route *rt;
	int ret;

	/* check socket state */
	if (sk->state != TCP_CLOSE)
		return -EISCONN;

	/* check address length */
	if (addrlen < sizeof(struct sockaddr_in))
		return -EINVAL;

	/* get route */
	rt = ip_rt_route(addr_in->sin_addr);
	if (!rt)
		return -ENETUNREACH;

	/* set source address */
	if (!sk->saddr)
		sk->saddr = rt->rt_dev->ip_addr;
	sk->rcv_saddr = sk->saddr;

	/* set destination */
	sk->daddr = addr_in->sin_addr;
	sk->dport = addr_in->sin_port;

	/* generate sequence */
	tp->iss = ntohl(rand());
	tp->snd_nxt = tp->iss;

	/* send SYN message */
	ret = tcp_send_skb(sk, NULL, 0, TCPCB_FLAG_SYN);
	if (ret)
		return ret;

	/* set socket state */
	tcp_set_state(sk, TCP_SYN_SENT);

	return 0;
}

/*
 * Find someone to accept.
 */
static struct sk_buff *tcp_find_established(struct sock *sk)
{
	struct sk_buff *skb;

	/* peek first packet */
	skb = skb_peek(&sk->receive_queue);
	if (!skb)
		return NULL;

	/* try to find an established socket */
	do {
		if (skb->sk->state == TCP_ESTABLISHED || skb->sk->state >= TCP_FIN_WAIT1)
			return skb;

		skb = skb->next;
	} while (skb != (struct sk_buff *) &sk->receive_queue);

	return NULL;
}

/*
 * Wait for an incoming connection.
 */
static struct sk_buff *wait_for_connect(struct sock *sk, time_t timeo, int *err)
{
	struct sk_buff *skb;

	for (;;) {
		/* sleep */
		timeo = sleep_on_timeout(sk->sleep, timeo);

		/* find establised connection */
		skb = tcp_find_established(sk);
		if (skb)
			return skb;

		/* handle signals */
		if (signal_pending(current)) {
			*err = -sock_intr_errno(timeo);
			return NULL;
		}

		/* timeout */
		if (!timeo) {
			*err = EAGAIN;
			return NULL;
		}
	}
}

/*
 * Accept a connection.
 */
static struct sock *tcp_accept(struct sock *sk, int flags)
{
	struct sock *sk_new;
	struct sk_buff *skb;
	int ret;

	/* socket must be listening */
	ret = EINVAL;
	if (sk->state != TCP_LISTEN)
		goto out;

	/* find establised connection */
	skb = tcp_find_established(sk);
	if (!skb) {
		/* non blocking : return */
		ret = EAGAIN;
		if (!sock_rcvtimeo(sk, flags & O_NONBLOCK))
			goto out;

		/* wait for connection */
		skb = wait_for_connect(sk, sk->rcvtimeo, &ret);
		if (!skb)
			goto out;
	}

	skb_unlink(skb);
	sk_new = skb->sk;
	skb_free(skb);
	sk->ack_backlog--;
	sk->err = 0;
	return sk_new;
out:
	sk->err = ret;
	return NULL;
}

/*
 * Set socket TCP state.
 */
void tcp_set_state(struct sock *sk, int state)
{
	/* set state */
	sk->state = state;

	/* TCP close : set a timer to close the socket */
	if (state == TCP_CLOSE)
		tcp_set_timer(sk, TCP_TIME_DONE, TCP_DONE_TIME);
}

/*
 * Switch to close state.
 */
static int tcp_close_state(struct sock *sk)
{
	int ns = TCP_CLOSE, send_fin = 0;

	/* compute next state */
	switch (sk->state) {
		case TCP_SYN_SENT:		/* no SYN back, no FIN needed */
			break;
		case TCP_SYN_RECV:
		case TCP_ESTABLISHED:		/* closedown begin */
			ns = TCP_FIN_WAIT1;
			send_fin = 1;
			break;
		case TCP_FIN_WAIT1:		/* already closing, or FIN sent : no change */
		case TCP_FIN_WAIT2:
		case TCP_CLOSING:
			ns = sk->state;
			break;
		case TCP_CLOSE:
		case TCP_LISTEN:
			break;
		case TCP_CLOSE_WAIT:		/* they have FIN'd us. We send our FIN and wait only for the ACK */
			ns = TCP_LAST_ACK;
			send_fin = 1;
			break;
	}

	/* set socket state */
	tcp_set_state(sk, ns);

	return send_fin;
}

/*
 * Close a TCP connection.
 */
static int tcp_close(struct sock *sk)
{
	struct sk_buff *skb;

	/* shutdown socket */
	sk->shutdown = SHUTDOWN_MASK;

	/* clear receive queue */
	while ((skb = skb_dequeue(&sk->receive_queue)) != NULL)
		skb_free(skb);

	/* switch to close state and send a FIN message if needed */
	if (tcp_close_state(sk))
		tcp_send_skb(sk, NULL, 0, TCPCB_FLAG_FIN | TCPCB_FLAG_ACK);

	/* set socket dead */
	sk->dead = 1;

	return 0;
}

/*
 * TCP get socket option.
 */
static int tcp_getsockopt(struct sock *sk, int level, int optname, void *optval, socklen_t *optlen)
{
	UNUSED(sk);
	UNUSED(level);
	UNUSED(optname);
	UNUSED(optval);
	UNUSED(optlen);
	printk("tcp_getsockopt: unknown option %d\n", optname);
	return 0;
}

/*
 * TCP set socket option.
 */
static int tcp_setsockopt(struct sock *sk, int level, int optname, void *optval, size_t optlen)
{
	UNUSED(sk);
	UNUSED(level);
	UNUSED(optname);
	UNUSED(optval);
	UNUSED(optlen);
	printk("tcp_setsockopt: unknown option %d\n", optname);
	return 0;
}

/*
 * TCP protocol.
 */
struct proto tcp_prot = {
	.handle		= tcp_handle,
	.close		= tcp_close,
	.recvmsg	= tcp_recvmsg,
	.sendmsg	= tcp_sendmsg,
	.connect	= tcp_connect,
	.accept		= tcp_accept,
	.poll		= tcp_poll,
	.getsockopt	= tcp_getsockopt,
	.setsockopt	= tcp_setsockopt,
};
