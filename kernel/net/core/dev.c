#include <net/inet/net.h>
#include <net/inet/ip.h>
#include <net/sock.h>
#include <fs/proc_fs.h>
#include <stdio.h>
#include <string.h>
#include <stderr.h>
#include <fcntl.h>

#define NETDEV_MAX_BACKLOG		300

/* receive queue */
static struct sk_buff_head *backlog = NULL;
static DECLARE_WAIT_QUEUE_HEAD(backlog_wait);

/*
 * Read net dev.
 */
static int dev_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	struct net_device_stats *stats;
	struct net_device *dev;
	struct list_head *pos;
	size_t len;

	/* print header */
	len = sprintf(page, "Inter-|   Receive                            "
		"                    |  Transmit\n"
		" face |bytes    packets errs drop fifo frame "
		"compressed multicast|bytes    packets errs "
		"drop fifo colls carrier compressed\n");

	/* print interfaces */
	list_for_each(pos, &net_devices) {
		dev = list_entry(pos, struct net_device, list);
		stats = &dev->stats;
		len += sprintf(page + len, "%6s:%8lu %7lu %4lu %4lu %4lu %5lu %10lu %9lu %8lu %7lu %4lu %4lu %4lu %5lu %7lu %10lu\n",
			dev->name,
			stats->rx_bytes,
			stats->rx_packets,
			stats->rx_errors,
			stats->rx_dropped + stats->rx_missed_errors,
			stats->rx_fifo_errors,
			stats->rx_length_errors + stats->rx_over_errors + stats->rx_crc_errors + stats->rx_frame_errors,
			stats->rx_compressed,
			stats->multicast,
			stats->tx_bytes,
			stats->tx_packets,
			stats->tx_errors,
			stats->tx_dropped,
			stats->tx_fifo_errors,
			stats->collisions,
			stats->tx_carrier_errors + stats->tx_aborted_errors + stats->tx_window_errors + stats->tx_heartbeat_errors,
			stats->tx_compressed);
	}

	/* end of file ? */
	if (off + count >= len)
		*eof = 1;

	/* set start buffer */
	*start = page + off;

	/* check offset */
	if (off >= len)
		return 0;

	/* compute length */
	len -= off;
	if (len > count)
		len = count;

	return len;
}

/*
 * Transmit a network packet.
 */
void dev_queue_xmit(struct net_device *dev, struct sk_buff *skb)
{
	/* rebuild hard header = find destination mac address */
	if (!skb->arp && dev->rebuild_header(dev, skb->raddr, skb))
		return;

	/* start transmission */
	dev->start_xmit(skb, dev);

	/* free socket buffer */
	if (skb->free)
		skb_free(skb);
}

/*
 * Network device ioctl.
 */
static int dev_ifsioc(struct ifreq *ifr, unsigned int cmd)
{
	struct net_device *dev;

	/* get network device */
	dev = net_device_find(ifr->ifr_ifrn.ifrn_name);
	if (!dev)
		return -EINVAL;

	switch (cmd) {
		case SIOCGIFFLAGS:
			ifr->ifr_ifru.ifru_flags = dev->flags;
			break;
		case SIOCGIFHWADDR:
		 	memcpy(ifr->ifr_ifru.ifru_hwaddr.sa_data, dev->hw_addr, dev->addr_len);
			ifr->ifr_ifru.ifru_hwaddr.sa_family = dev->type;
			break;
		case SIOCGIFINDEX:
			ifr->ifr_ifru.ifru_ivalue = dev->index;
			break;
		case SIOCGIFMETRIC:
			ifr->ifr_ifru.ifru_ivalue = 0;
			break;
		case SIOCGIFMTU:
			ifr->ifr_ifru.ifru_mtu = dev->mtu;
			break;
		case SIOCGIFTXQLEN:
			ifr->ifr_ifru.ifru_ivalue = dev->tx_queue_len;
			break;
		case SIOCSIFFLAGS:
			if (!suser())
				return -EPERM;
			dev->flags = ifr->ifr_ifru.ifru_flags;
			break;
		default:
			return -EINVAL;
	}

	return 0;
}

/*
 * Get network devices configuration.
 */
int dev_ifconf(struct ifconf *ifc)
{
	char *ptr = ifc->ifc_ifcu.ifcu_buf;
	size_t len = ifc->ifc_len;
	struct net_device *dev;
	struct list_head *pos;
	struct ifreq ifr;

	/* for each network device */
	list_for_each(pos, &net_devices) {
		dev = list_entry(pos, struct net_device, list);

		if (len < sizeof(struct ifreq))
			break;

		/* set name/address */
		memset(&ifr, 0, sizeof(struct ifreq));
		strcpy(ifr.ifr_ifrn.ifrn_name, dev->name);
		(*(struct sockaddr_in *) &ifr.ifr_ifru.ifru_addr).sin_family = AF_INET;
		(*(struct sockaddr_in *) &ifr.ifr_ifru.ifru_addr).sin_addr = dev->ip_addr;

		/* copy to ifconf */
		memcpy(ptr, &ifr, sizeof(struct ifreq));
		ptr += sizeof(struct ifreq);
		len -= sizeof(struct ifreq);
	}

	/* set length */
	ifc->ifc_len = ptr - ifc->ifc_ifcu.ifcu_buf;
	ifc->ifc_ifcu.ifcu_req = (struct ifreq *) ifc->ifc_ifcu.ifcu_buf;

	return 0;
}

/*
 * Network device ioctl.
 */
int dev_ioctl(unsigned int cmd, void *arg)
{
	switch (cmd) {
		case SIOCGIFCONF:
			return dev_ifconf((struct ifconf *) arg);
		case SIOCGIFFLAGS:
		case SIOCGIFHWADDR:
		case SIOCGIFINDEX:
		case SIOCGIFMETRIC:
		case SIOCGIFMTU:
		case SIOCGIFTXQLEN:
		case SIOCSIFFLAGS:
			return dev_ifsioc((struct ifreq *) arg, cmd);
		default:
			printk("dev_ioctl : unknown ioctl cmd 0x%x\n", cmd);
			return -EINVAL;
	}
}

/*
 * Receive a packet from a device driver.
 */
void netif_rx(struct sk_buff *skb)
{
	/* receive queue full */
	if (backlog->len > NETDEV_MAX_BACKLOG) {
		skb_free(skb);
		return;
	}

	/* add it to receive queue */
	skb_queue_tail(backlog, skb);
	wake_up(&backlog_wait);
}

/*
 * Handle received packets = kernel thread.
 */
int net_handle(void *arg)
{
	struct sk_buff *skb;

	UNUSED(arg);

	for (;;) {
		/* disable interrupts */
		irq_disable();

		/* get next packet or sleep */
		skb = skb_dequeue(backlog);
		if (!skb) {
			sleep_on(&backlog_wait);
			continue;
		}

		/* handle packet */
		skb_handle(skb);
	}

	return 0;
}

/*
 * Init network devices.
 */
int init_net_dev()
{
	struct proc_dir_entry *de;

	/* allocate receive queue */
	backlog = (struct sk_buff_head *) kmalloc(sizeof(struct sk_buff_head));
	if (!backlog)
		return -ENOMEM;

	/* init receive queue */
	skb_queue_head_init(backlog);

	/* register net/dev procfs entry */
	de = create_proc_read_entry("dev", 0, proc_net, dev_read_proc);
	if (!de) {
		kfree(backlog);
		return -EINVAL;
	}

	return 0;
}
