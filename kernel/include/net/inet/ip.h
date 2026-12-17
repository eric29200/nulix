#ifndef _IP_H_
#define _IP_H_

#include <net/sk_buff.h>

#define IP_PROTO_IP			0x00
#define IP_PROTO_ICMP			0x01
#define IP_PROTO_TCP			0x06
#define IP_PROTO_UDP			0x11

#define IP_START_DYN_PORT		1024

#define IPV4_DEFAULT_TTL		64

#define ip_version(ip_packet)		(((ip_packet)->version & 0xF0) >> 4)

/*
 * IPv4 header.
 */
struct ip_header {
	uint8_t		ihl:4;
	uint8_t		version:4;
	uint8_t		tos;
	uint16_t	length;
	uint16_t	id;
	uint16_t	fragment_offset;
	uint8_t		ttl;
	uint8_t		protocol;
	uint16_t	chksum;
	uint32_t	src_addr;
	uint32_t	dst_addr;
} __attribute__ ((packed));

int ip_chk_addr(uint32_t addr);
uint32_t ip_my_addr();
int ip_build_header(struct sk_buff *skb, uint32_t daddr, size_t size, struct net_device **dev, int ttl);
int ip_build_xmit(struct sock *sk, void getfrag(const void *, char *, size_t), const void *frag, size_t size, uint32_t daddr, int flags);
void ip_receive(struct sk_buff *skb);
int ip_getsockopt(struct sock *sk, int level, int optname, void *optval, socklen_t *optlen);
int ip_setsockopt(struct sock *sk, int level, int optname, void *optval, size_t optlen);

#endif
