/*
**
**  network.c - ds200sim: the network behind the transceiver
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** Frames pass between the LANCE and a backend without their FCS:
**
**   none     nothing is connected beyond the transceiver (the external
**            loopback still works: the transceiver echoes the frames)
**   mop      the built-in MOP load host (mop.c)
**   tap:NAME an existing Linux TAP interface, frames as they are
**   (--network-noise N adds N frames a second of other stations'
**   traffic to any of these: broadcasts, LAT and MOP multicasts, and
**   unicasts to other stations, as on a busy LAN)
**   eth:NAME an Ethernet interface itself, through a raw packet socket on
**            Linux (root or CAP_NET_RAW) or a BPF device on MacOS X
**            (root, or access to /dev/bpf*): the interface is put in
**            promiscuous mode while the simulator runs, since the
**            simulated unit has a station address of its own, and the
**            frames that programs on this machine send out of the
**            interface (a local mopd, for example) reach the unit too;
**            the interface also joins the multicast groups a DECserver
**            listens to, which a wireless interface needs even when it is
**            promiscuous (on MacOS X this needs root, and the groups are
**            left again when the simulator stops)
**
** When the unit is given the interface's own address (as it must be on
** a wireless interface, which sends frames only from that address), the
** frames to that address are the host's as much as the unit's: of those,
** the unit is given only MOP, LAT, loopback and 802.3 frames, and the
** host's own traffic (IP, ARP and the rest) is left to the host.  With
** that traffic, the boot ROM loses MOP replies and its loads fail: a
** frame that arrives when it has no receive buffer posted goes to its
** discard buffer and is ignored.
**
** Frames for the LANCE are queued with the simulated time at which they
** arrive, so that a backend's replies take a little time, as on a real
** network.
**
*/

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>

#if defined(__linux__)
#include <arpa/inet.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <linux/if_tun.h>
#include <sys/socket.h>
#elif defined(__APPLE__)
#include <sys/types.h>
#include <sys/socket.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/bpf.h>
#include <ifaddrs.h>
#endif

#include "sim.h"

#define QUEUE_SIZE      64
#define FRAME_MIN       60	/* the shortest frame, without its FCS */
#define BPF_BUFFER      65536	/* the BPF buffer asked for on MacOS X */
#define GROUPS          5	/* the multicast groups joined by eth: */

struct queued_frame
{
  uint64_t when;
  int length;
  unsigned char data[NET_FRAME_MAX];
};

int net_init(int, const char *, const char *);
static int tap_open(const char *);
static int eth_open(const char *);
static void read_frames(void);
static void leave_groups(void);
static void check_shared(const char *, const unsigned char *);
void net_transmit(const unsigned char *, int);
void net_deliver(const unsigned char *, int, uint64_t);
void net_advance(uint64_t);
static void noise_frame(uint64_t);
void net_poll(void);
static void receive_frame(const unsigned char *, size_t);
void net_close(void);

static int backend, tap_fd, queue_head, queue_count, own_known, shared;
static struct queued_frame queue[QUEUE_SIZE];
static unsigned char own_address[6];
static uint64_t next_noise;
static uint32_t noise_seed;
static unsigned char *bpf_buffer;
static size_t bpf_size;
static int group_fd, groups_joined;
static char group_interface[32];

/*
** LAT service announcements and solicitations, MOP dump/load and remote
** console, and Ethernet loopback assistance
*/
static const unsigned char groups[GROUPS][6] = {
  {0x09, 0x00, 0x2b, 0x00, 0x00, 0x0f},
  {0x09, 0x00, 0x2b, 0x02, 0x01, 0x04},
  {0xab, 0x00, 0x00, 0x01, 0x00, 0x00},
  {0xab, 0x00, 0x00, 0x02, 0x00, 0x00},
  {0xcf, 0x00, 0x00, 0x00, 0x00, 0x00}
};


int
net_init(int kind, const char *tap_name, const char *load_path)
{
  backend = kind;
  tap_fd = -1;
  bpf_buffer = NULL;
  bpf_size = 0;
  group_fd = -1;
  groups_joined = 0;
  group_interface[0] = '\0';
  queue_head = 0;
  queue_count = 0;
  own_known = 0;
  shared = 0;
  next_noise = 0;
  noise_seed = 12345;

  switch (kind)
    {
    case NET_MOP:
      return(mop_init(load_path));

    case NET_TAP:
      return(tap_open(tap_name));

    case NET_ETH:
      return(eth_open(tap_name));

    default:
      return(0);
    }
}


#if defined(__linux__)
/* Attaches to an existing TAP interface */
static int
tap_open(const char *name)
{
  struct ifreq ifr;
  int flags;


  tap_fd = open("/dev/net/tun", O_RDWR);

  if (tap_fd < 0)
    {
      sim_message("cannot open /dev/net/tun: %s", strerror(errno));
      return(-1);
    }

  memset(&ifr, 0, sizeof(ifr));
  ifr.ifr_flags = IFF_TAP | IFF_NO_PI;
  strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);

  if (ioctl(tap_fd, TUNSETIFF, &ifr) < 0)
    {
      sim_message("cannot attach to the TAP interface %s: %s", name,
		  strerror(errno));
      close(tap_fd);
      tap_fd = -1;
      return(-1);
    }

  flags = fcntl(tap_fd, F_GETFL);
  fcntl(tap_fd, F_SETFL, flags | O_NONBLOCK);
  sim_message("network: TAP interface %s", name);

  return(0);
}


/*
** Opens a raw packet socket on an Ethernet interface, in promiscuous mode
** (the kernel ends that when the socket is closed).
*/
static int
eth_open(const char *name)
{
  struct sockaddr_ll sll;
  struct packet_mreq mreq;
  struct ifreq ifr;
  unsigned int index;
  int i, flags;


  index = if_nametoindex(name);

  if (index == 0)
    {
      sim_message("no network interface %s", name);
      return(-1);
    }

  tap_fd = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL));

  if (tap_fd < 0)
    {
      sim_message("cannot open a raw socket (eth:%s needs root or "
		  "CAP_NET_RAW): %s", name, strerror(errno));
      return(-1);
    }

  memset(&sll, 0, sizeof(sll));
  sll.sll_family = AF_PACKET;
  sll.sll_protocol = htons(ETH_P_ALL);
  sll.sll_ifindex = (int)index;

  if (bind(tap_fd, (struct sockaddr *)&sll, sizeof(sll)) < 0)
    {
      sim_message("cannot bind to %s: %s", name, strerror(errno));
      close(tap_fd);
      tap_fd = -1;
      return(-1);
    }

  memset(&ifr, 0, sizeof(ifr));
  strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);

  if (ioctl(tap_fd, SIOCGIFHWADDR, &ifr) == 0
      && ifr.ifr_hwaddr.sa_family == ARPHRD_ETHER)
    check_shared(name, (const unsigned char *)ifr.ifr_hwaddr.sa_data);

  memset(&mreq, 0, sizeof(mreq));
  mreq.mr_ifindex = (int)index;
  mreq.mr_type = PACKET_MR_PROMISC;

  if (setsockopt(tap_fd, SOL_PACKET, PACKET_ADD_MEMBERSHIP, &mreq,
		 sizeof(mreq)) < 0)
    sim_message("cannot make %s promiscuous: %s", name, strerror(errno));

  for (i = 0; i < GROUPS; i++)
    {
      memset(&mreq, 0, sizeof(mreq));
      mreq.mr_ifindex = (int)index;
      mreq.mr_type = PACKET_MR_MULTICAST;
      mreq.mr_alen = 6;
      memcpy(mreq.mr_address, groups[i], 6);

      if (setsockopt(tap_fd, SOL_PACKET, PACKET_ADD_MEMBERSHIP, &mreq,
		     sizeof(mreq)) < 0)
	{
	  sim_message("cannot join the multicast groups on %s: %s", name,
		      strerror(errno));
	  break;
	}
    }

  flags = fcntl(tap_fd, F_GETFL);
  fcntl(tap_fd, F_SETFL, flags | O_NONBLOCK);
  sim_message("network: Ethernet interface %s", name);

  return(0);
}


/* Reads the waiting frames, one a read */
static void
read_frames(void)
{
  unsigned char frame[NET_FRAME_MAX + 64];
  ssize_t got;


  while (1)
    {
      got = read(tap_fd, frame, sizeof(frame));

      if (got <= 0)
	break;

      receive_frame(frame, (size_t)got);
    }
}


/* The kernel leaves the groups when the socket is closed */
static void
leave_groups(void)
{
}


#elif defined(__APPLE__)
static int
tap_open(const char *name)
{
  sim_message("TAP interfaces (tap:%s) are supported on Linux only", name);
  return(-1);
}


/*
** Opens a BPF device on an Ethernet interface, in promiscuous mode (the
** kernel ends that when the device is closed).  The unit's frames are
** sent with its own source address, and the frames that other programs
** on this machine send out of the interface are seen as well.
*/
static int
eth_open(const char *name)
{
  struct ifreq ifr;
  struct ifaddrs *list, *entry;
  struct sockaddr_dl *link;
  char path[32];
  unsigned int value;
  int i, flags, error;


  if (if_nametoindex(name) == 0)
    {
      sim_message("no network interface %s", name);
      return(-1);
    }

  error = ENOENT;

  for (i = 0; i < 256; i++)
    {
      snprintf(path, sizeof(path), "/dev/bpf%d", i);
      tap_fd = open(path, O_RDWR);

      if (tap_fd >= 0)
	break;

      error = errno;

      if (error != EBUSY)
	break;
    }

  if (tap_fd < 0)
    {
      sim_message("cannot open a BPF device (eth:%s needs root, or read and "
		  "write access to /dev/bpf*): %s", name, strerror(error));
      return(-1);
    }

  value = BPF_BUFFER;
  ioctl(tap_fd, BIOCSBLEN, &value);
  memset(&ifr, 0, sizeof(ifr));
  strncpy(ifr.ifr_name, name, sizeof(ifr.ifr_name) - 1);

  if (ioctl(tap_fd, BIOCSETIF, &ifr) < 0)
    {
      sim_message("cannot attach to %s: %s", name, strerror(errno));
      close(tap_fd);
      tap_fd = -1;
      return(-1);
    }

  if (ioctl(tap_fd, BIOCGDLT, &value) < 0 || value != DLT_EN10MB)
    {
      sim_message("%s is not an Ethernet interface", name);
      close(tap_fd);
      tap_fd = -1;
      return(-1);
    }

  value = 1;

  if (ioctl(tap_fd, BIOCIMMEDIATE, &value) < 0
      || ioctl(tap_fd, BIOCSHDRCMPLT, &value) < 0
      || ioctl(tap_fd, BIOCSSEESENT, &value) < 0
      || ioctl(tap_fd, BIOCGBLEN, &value) < 0)
    {
      sim_message("cannot set up the BPF device for %s: %s", name,
		  strerror(errno));
      close(tap_fd);
      tap_fd = -1;
      return(-1);
    }

  bpf_size = value;
  bpf_buffer = malloc(bpf_size);

  if (bpf_buffer == NULL)
    {
      sim_message("out of memory");
      close(tap_fd);
      tap_fd = -1;
      return(-1);
    }

  if (getifaddrs(&list) == 0)
    {
      for (entry = list; entry != NULL; entry = entry->ifa_next)
	{
	  if (entry->ifa_addr == NULL
	      || entry->ifa_addr->sa_family != AF_LINK
	      || strcmp(entry->ifa_name, name) != 0)
	    continue;

	  link = (struct sockaddr_dl *)(void *)entry->ifa_addr;

	  if (link->sdl_alen == 6)
	    check_shared(name, (const unsigned char *)LLADDR(link));
	}

      freeifaddrs(list);
    }

  if (ioctl(tap_fd, BIOCPROMISC, NULL) < 0)
    sim_message("cannot make %s promiscuous: %s", name, strerror(errno));

  group_fd = socket(AF_INET, SOCK_DGRAM, 0);
  strncpy(group_interface, name, sizeof(group_interface) - 1);

  for (i = 0; i < GROUPS && group_fd >= 0; i++)
    {
      memset(&ifr, 0, sizeof(ifr));
      strncpy(ifr.ifr_name, name, sizeof(ifr.ifr_name) - 1);
      ifr.ifr_addr.sa_family = AF_UNSPEC;
      ifr.ifr_addr.sa_len = sizeof(ifr.ifr_addr);
      memcpy(ifr.ifr_addr.sa_data, groups[i], 6);

      if (ioctl(group_fd, SIOCADDMULTI, &ifr) < 0)
	{
	  sim_message("cannot join the multicast groups on %s (this needs "
		      "root): %s", name, strerror(errno));
	  break;
	}

      groups_joined++;
    }

  flags = fcntl(tap_fd, F_GETFL);
  fcntl(tap_fd, F_SETFL, flags | O_NONBLOCK);
  sim_message("network: Ethernet interface %s", name);

  return(0);
}


/*
** Reads the waiting frames; a read from a BPF device returns as many as
** fit in its buffer, each after a header of its own.
*/
static void
read_frames(void)
{
  struct bpf_hdr *header;
  ssize_t got;
  size_t offset, end;


  while (1)
    {
      got = read(tap_fd, bpf_buffer, bpf_size);

      if (got <= 0)
	break;

      offset = 0;

      while (offset + sizeof(struct bpf_hdr) <= (size_t)got)
	{
	  header = (struct bpf_hdr *)(bpf_buffer + offset);
	  end = offset + header->bh_hdrlen + header->bh_caplen;

	  if (end > (size_t)got)
	    break;

	  if (header->bh_caplen == header->bh_datalen)
	    receive_frame(bpf_buffer + offset + header->bh_hdrlen,
			  header->bh_caplen);

	  offset += BPF_WORDALIGN(header->bh_hdrlen + header->bh_caplen);
	}
    }
}


/*
** Leaves the multicast groups, which on MacOS X outlive the process that
** joined them
*/
static void
leave_groups(void)
{
  struct ifreq ifr;


  while (groups_joined > 0)
    {
      groups_joined--;
      memset(&ifr, 0, sizeof(ifr));
      strncpy(ifr.ifr_name, group_interface, sizeof(ifr.ifr_name) - 1);
      ifr.ifr_addr.sa_family = AF_UNSPEC;
      ifr.ifr_addr.sa_len = sizeof(ifr.ifr_addr);
      memcpy(ifr.ifr_addr.sa_data, groups[groups_joined], 6);
      ioctl(group_fd, SIOCDELMULTI, &ifr);
    }

  if (group_fd >= 0)
    close(group_fd);

  group_fd = -1;
}


#else
static int
tap_open(const char *name)
{
  sim_message("TAP interfaces (tap:%s) are supported on Linux only", name);
  return(-1);
}


static int
eth_open(const char *name)
{
  sim_message("raw Ethernet interfaces (eth:%s) are supported on Linux "
	      "and MacOS X only", name);
  return(-1);
}


static void
read_frames(void)
{
}


static void
leave_groups(void)
{
}


#endif


/*
** Notes whether the unit has the interface's own address, whose frames
** it then shares with the host.
*/
static void
check_shared(const char *name, const unsigned char *address)
{
  if (memcmp(address, sim_cfg.ethernet, 6) != 0)
    return;

  shared = 1;
  sim_message("network: the unit has %s's own address; of the frames to "
	      "it, the unit is given MOP, LAT, loopback and 802.3 frames, "
	      "and the rest are left to this machine", name);
}


/* A frame from the LANCE to the network */
void
net_transmit(const unsigned char *frame, int length)
{
  ssize_t written;


  switch (backend)
    {
    case NET_MOP:
      mop_frame(frame, length);
      break;

    case NET_TAP:
    case NET_ETH:
      if (length >= 12)
	{
	  memcpy(own_address, frame + 6, 6);
	  own_known = 1;
	}

      written = write(tap_fd, frame, (size_t)length);

      if (written < 0 && errno != EAGAIN)
	sim_verbose("network: write failed: %s", strerror(errno));
      break;

    default:
      break;
    }
}


/* Queues a frame for the LANCE, to arrive at the given time */
void
net_deliver(const unsigned char *frame, int length, uint64_t when)
{
  struct queued_frame *q;


  if (queue_count == QUEUE_SIZE || length > NET_FRAME_MAX)
    return;

  q = &queue[(queue_head + queue_count) % QUEUE_SIZE];
  q->when = when;
  q->length = length;
  memcpy(q->data, frame, (size_t)length);
  queue_count++;
}


/* Hands the LANCE the frames that have arrived by now */
void
net_advance(uint64_t now)
{
  struct queued_frame *q;


  if (sim_cfg.noise > 0 && now >= next_noise)
    {
      noise_frame(now);
      next_noise = now + SIM_CPU_HZ / (uint64_t) sim_cfg.noise;
    }

  while (queue_count > 0)
    {
      q = &queue[queue_head];

      if (q->when > now)
	break;

      lance_receive(q->data, q->length);
      queue_head = (queue_head + 1) % QUEUE_SIZE;
      queue_count--;
    }
}


/*
** Makes one frame of another station's traffic: a broadcast, a LAT
** service announcement, a MOP SYSTEM ID or a unicast to some other
** station, from one of a few made-up stations.
*/
static void
noise_frame(uint64_t now)
{
  static const unsigned char destinations[3][6] = {
    {0xff, 0xff, 0xff, 0xff, 0xff, 0xff},
    {0x09, 0x00, 0x2b, 0x00, 0x00, 0x0f},
    {0xab, 0x00, 0x00, 0x02, 0x00, 0x00}
  };
  static const unsigned int types[4] = { 0x0806, 0x6004, 0x6002, 0x0800 };
  unsigned char frame[NET_FRAME_MAX];
  int kind, length, i;


  noise_seed = noise_seed * 1103515245 + 12345;
  kind = (int)((noise_seed >> 16) & 3);
  length = 60 + (int)((noise_seed >> 8) % 400);

  if (kind < 3)
    memcpy(frame, destinations[kind], 6);
  else
    {
      frame[0] = 0x08;
      frame[1] = 0x00;
      frame[2] = 0x2b;
      frame[3] = 0x77;
      frame[4] = (unsigned char)(noise_seed >> 4);
      frame[5] = (unsigned char)(noise_seed >> 12);
    }

  frame[6] = 0xaa;
  frame[7] = 0x00;
  frame[8] = 0x04;
  frame[9] = 0x00;
  frame[10] = (unsigned char)(noise_seed >> 20);
  frame[11] = 0xfc;
  frame[12] = (unsigned char)(types[kind] >> 8);
  frame[13] = (unsigned char)types[kind];

  for (i = 14; i < length; i++)
    frame[i] = (unsigned char)(noise_seed >> (i & 15));

  net_deliver(frame, length, now);
}


/* Reads the frames waiting on the TAP or Ethernet interface */
void
net_poll(void)
{
  if ((backend != NET_TAP && backend != NET_ETH) || tap_fd < 0)
    return;

  read_frames();
}


/*
** Passes on a frame from the TAP or Ethernet interface.  On an Ethernet
** interface the frames going out are seen too: the unit's own are
** dropped, those of other programs on this machine are passed on.  When
** the unit has the interface's own address, frames to it that are not
** MOP, LAT, loopback or 802.3 are the host's, and are dropped.  Short
** frames (from this machine, not yet padded) are padded to the minimum
** length.
*/
static void
receive_frame(const unsigned char *data, size_t length)
{
  unsigned char frame[FRAME_MIN];
  unsigned int type;
  int dec_frame;


  if (length < 14 || length > NET_FRAME_MAX)
    return;

  if (own_known && memcmp(data + 6, own_address, 6) == 0)
    return;

  if (shared && memcmp(data, sim_cfg.ethernet, 6) == 0)
    {
      type = (unsigned int)data[12] << 8 | data[13];
      dec_frame = type < 0x0600 || (type >= 0x6000 && type <= 0x600f)
	|| type == 0x9000;

      if (!dec_frame)
	return;
    }

  if (length < FRAME_MIN)
    {
      memset(frame, 0, sizeof(frame));
      memcpy(frame, data, length);
      net_deliver(frame, FRAME_MIN, cpu_now());
    }
  else
    net_deliver(data, (int)length, cpu_now());
}


void
net_close(void)
{
  if (backend == NET_MOP)
    mop_report();

  leave_groups();

  if (tap_fd >= 0)
    close(tap_fd);

  tap_fd = -1;
  free(bpf_buffer);
  bpf_buffer = NULL;
}
