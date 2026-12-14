/*
**
**  lance.c - ds200sim: the Am7990 LANCE Ethernet controller
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The register data port is at 0x100080 and the address port at 0x100082.
** CSR0 is the control and status register (the interrupt bits are
** cleared by writing ones), CSR1 and CSR2 the init block address, CSR3
** the bus control (BSWP); CSR1-3 are written only while the LANCE is
** stopped.  INIT and STRT act when they are set while clear: the firmware
** writes CSR0 back as it read it to clear the interrupt bits, and must
** not restart the LANCE by doing so.  INIT reads the init block from RAM by DMA: MODE, the physical
** address, the logical address filter and the two descriptor rings.
** Descriptors and the init block are 16-bit words; frame data is moved
** in words too, and with BSWP clear the first byte of each word is its
** low byte (the odd address on this big-endian bus), with BSWP set its
** high byte.
**
** A frame is transmitted from the buffers of one or more descriptors
** (STP to ENP); unless MODE DTCR is set the LANCE appends the FCS.  The
** frame takes its time on the wire, 0.8 us a byte.  Internal loopback
** (MODE INTL and LOOP) gives the frame straight to the receiver; external
** loopback (LOOP alone) sends it to the network and receives it again
** through the transceiver; otherwise it goes to the network.  Forced
** collisions (COLL) make the transmission fail with RTRY.  After each
** transmission outside internal loopback, the transceiver's heartbeat is
** expected; without it (--no-heartbeat) CERR is set.
**
** A received frame passes the address filter (the physical address,
** broadcast, multicast through the logical address filter, whose bit is
** chosen by the top six bits of the CRC-32 of the destination address,
** or everything in promiscuous mode) and is stored with its FCS through
** as many receive descriptors as it needs.  A frame that finds no
** descriptor owned by the LANCE is missed (MISS).  A received FCS that
** does not match sets CRC in the descriptor.  The LANCE interrupts at
** level 3.  It is reset by WARM_CLR and by a RAM parity error.
**
*/

#include <string.h>

#include "sim.h"

#define CSR0_ERR        0x8000
#define CSR0_BABL       0x4000
#define CSR0_CERR       0x2000
#define CSR0_MISS       0x1000
#define CSR0_MERR       0x0800
#define CSR0_RINT       0x0400
#define CSR0_TINT       0x0200
#define CSR0_IDON       0x0100
#define CSR0_INTR       0x0080
#define CSR0_INEA       0x0040
#define CSR0_RXON       0x0020
#define CSR0_TXON       0x0010
#define CSR0_TDMD       0x0008
#define CSR0_STOP       0x0004
#define CSR0_STRT       0x0002
#define CSR0_INIT       0x0001

#define MODE_PROM       0x8000
#define MODE_INTL       0x0040
#define MODE_DRTY       0x0020
#define MODE_COLL       0x0010
#define MODE_DTCR       0x0008
#define MODE_LOOP       0x0004
#define MODE_DTX        0x0002
#define MODE_DRX        0x0001

#define DESC_OWN        0x8000
#define DESC_ERR        0x4000
#define DESC_STP        0x0200
#define DESC_ENP        0x0100
#define RMD_FRAM        0x2000
#define RMD_OFLO        0x1000
#define RMD_CRC         0x0800
#define RMD_BUFF        0x0400
#define TMD_MORE        0x1000
#define TMD3_BUFF       0x8000
#define TMD3_UFLO       0x4000
#define TMD3_LCAR       0x0800
#define TMD3_RTRY       0x0400

#define CSR3_BSWP       0x0004

/* The transmit ring is polled every 1.6 ms */
#define POLL_CYCLES     16000

/*
** Initialization (twelve DMA reads) takes about 10 us; the boot ROM waits
** only some 50 us for IDON.
*/
#define INIT_CYCLES     100

void lance_init(void);
void lance_reset(void);
static void stop(void);
static void update_irq(void);
static uint32_t crc32(const unsigned char *, int, int);
static unsigned int mem_byte(uint32_t);
static void mem_put_byte(uint32_t, unsigned int);
static void initialize(void);
static void start(void);
static void csr0_write(unsigned int);
unsigned int lance_read(int);
void lance_write(int, unsigned int);
static uint32_t desc_addr(int, int);
static void transmit_poll(uint64_t);
static void transmit_complete(void);
static int address_match(const unsigned char *);
static void receive(const unsigned char *, int, int);
void lance_receive(const unsigned char *, int);
void lance_advance(uint64_t);

static unsigned int csr0, csr1, csr2, csr3, rap, mode;
static unsigned char padr[6];
static unsigned int ladrf[4];
static uint32_t rdra, tdra;
static int rlen, tlen, rx_index, tx_index, init_pending, start_pending;
static int tx_busy, tx_first, tx_count;
static uint64_t init_done_at, tx_done_at, next_poll;
static unsigned char tx_frame[NET_FRAME_MAX + 64];
static int tx_length, tx_status;


void
lance_init(void)
{
  lance_reset();
}


/* The hardware reset: stopped, CSR3 cleared */
void
lance_reset(void)
{
  rap = 0;
  stop();
}


/*
** STOP, by the reset or by CSR0.  It also clears CSR3: self test 27 sets
** BSWP and self test 28, which needs it clear, only sets STOP before it
** starts the LANCE again.
*/
static void
stop(void)
{
  csr3 = 0;
  csr0 = CSR0_STOP;
  init_pending = 0;
  start_pending = 0;
  tx_busy = 0;
  update_irq();
}


/* INTR (and ERR) from the status bits; the interrupt when INEA is set */
static void
update_irq(void)
{
  csr0 &= ~(CSR0_ERR | CSR0_INTR);

  if (csr0 & (CSR0_BABL | CSR0_CERR | CSR0_MISS | CSR0_MERR))
    csr0 |= CSR0_ERR;

  if (csr0 & (CSR0_BABL | CSR0_MISS | CSR0_MERR | CSR0_RINT | CSR0_TINT
	      | CSR0_IDON))
    csr0 |= CSR0_INTR;

  irq_set(IRQ_LEVEL_LANCE, IRQ_SRC_LANCE,
	  (csr0 & CSR0_INTR) && (csr0 & CSR0_INEA));
}


/*
** The Ethernet CRC-32, bits taken least significant first.  With final
** set it returns the complemented value that is sent as the FCS; without
** it, the raw register that the logical address filter hashes.
*/
static uint32_t
crc32(const unsigned char *data, int length, int final)
{
  uint32_t crc;
  int i, bit;


  crc = 0xffffffffu;

  for (i = 0; i < length; i++)
    {
      crc ^= data[i];

      for (bit = 0; bit < 8; bit++)
	crc = (crc & 1) ? (crc >> 1) ^ 0xedb88320u : crc >> 1;
    }

  return(final ? ~crc : crc);
}


/* A byte of frame data in memory, as the LANCE sees it */
static unsigned int
mem_byte(uint32_t addr)
{
  unsigned int word;


  word = cpu_dma_read_16(addr & ~1u);

  if ((csr3 & CSR3_BSWP) ? !(addr & 1) : (addr & 1))
    return(word >> 8);
  return(word & 0xff);
}


static void
mem_put_byte(uint32_t addr, unsigned int value)
{
  unsigned int word;


  word = cpu_dma_read_16(addr & ~1u);

  if ((csr3 & CSR3_BSWP) ? !(addr & 1) : (addr & 1))
    word = (word & 0x00ff) | (value & 0xff) << 8;
  else
    word = (word & 0xff00) | (value & 0xff);

  cpu_dma_write_16(addr & ~1u, word);
}


/* Reads the init block */
static void
initialize(void)
{
  uint32_t iadr;
  unsigned int word;
  int i;


  iadr = (uint32_t)(csr2 & 0xff) << 16 | (csr1 & 0xfffe);
  mode = cpu_dma_read_16(iadr);

  for (i = 0; i < 3; i++)
    {
      word = cpu_dma_read_16(iadr + 2 + 2 * (uint32_t)i);
      padr[2 * i] = (unsigned char)word;
      padr[2 * i + 1] = (unsigned char)(word >> 8);
    }

  for (i = 0; i < 4; i++)
    ladrf[i] = cpu_dma_read_16(iadr + 8 + 2 * (uint32_t)i);

  word = cpu_dma_read_16(iadr + 18);
  rdra =
    (uint32_t)(word & 0xff) << 16 | (cpu_dma_read_16(iadr + 16) & 0xfff8);
  rlen = 1 << ((word >> 13) & 7);
  word = cpu_dma_read_16(iadr + 22);
  tdra =
    (uint32_t)(word & 0xff) << 16 | (cpu_dma_read_16(iadr + 20) & 0xfff8);
  tlen = 1 << ((word >> 13) & 7);
  rx_index = 0;
  tx_index = 0;
  sim_verbose("LANCE: init block %06x: MODE %04x, address "
	      "%02x-%02x-%02x-%02x-%02x-%02x, %d rx at %06x, %d tx at %06x",
	      iadr, mode, padr[0], padr[1], padr[2], padr[3], padr[4],
	      padr[5], rlen, rdra, tlen, tdra);
}


static void
start(void)
{
  csr0 |= CSR0_STRT;
  csr0 &= ~CSR0_STOP;

  if (!(mode & MODE_DTX))
    csr0 |= CSR0_TXON;

  if (!(mode & MODE_DRX))
    csr0 |= CSR0_RXON;

  next_poll = cpu_now();
}


static void
csr0_write(unsigned int value)
{
  csr0 &= ~(value & (CSR0_BABL | CSR0_CERR | CSR0_MISS | CSR0_MERR
		     | CSR0_RINT | CSR0_TINT | CSR0_IDON));

  if (value & CSR0_STOP)
    {
      stop();
      return;
    }

  csr0 = (csr0 & ~CSR0_INEA) | (value & CSR0_INEA);

  if ((value & CSR0_INIT) && !(csr0 & CSR0_INIT))
    {
      csr0 &= ~(CSR0_STOP | CSR0_TXON | CSR0_RXON);
      csr0 |= CSR0_INIT;
      init_pending = 1;
      init_done_at = cpu_now() + INIT_CYCLES;
      start_pending = (value & CSR0_STRT) != 0;
    }
  else if ((value & CSR0_STRT) && !(csr0 & CSR0_STRT))
    {
      if (init_pending)
	start_pending = 1;
      else
	start();
    }

  if ((value & CSR0_TDMD) && (csr0 & CSR0_TXON))
    next_poll = cpu_now();

  update_irq();
}


unsigned int
lance_read(int reg)
{
  if (reg)
    return(rap);

  switch (rap)
    {
    case 0:
      return(csr0);

    case 1:
      return(csr1);

    case 2:
      return(csr2);

    default:
      return(csr3);
    }
}


void
lance_write(int reg, unsigned int value)
{
  if (reg)
    {
      rap = value & 3;
      return;
    }

  if (rap == 0)
    {
      csr0_write(value);
      return;
    }

  if (!(csr0 & CSR0_STOP))
    return;

  switch (rap)
    {
    case 1:
      csr1 = value & 0xfffe;
      break;

    case 2:
      csr2 = value & 0x00ff;
      break;

    default:
      csr3 = value & 0x0007;
      break;
    }
}


/* The address of descriptor i of the receive (rx = 1) or transmit ring */
static uint32_t
desc_addr(int rx, int i)
{
  if (rx)
    return(rdra + 8 * (uint32_t)(i & (rlen - 1)));
  return(tdra + 8 * (uint32_t)(i & (tlen - 1)));
}


/* Looks for a frame to send in the transmit ring and starts sending it */
static void
transmit_poll(uint64_t now)
{
  uint32_t desc, buffer;
  unsigned int tmd1, count, i;
  int n;


  desc = desc_addr(0, tx_index);
  tmd1 = cpu_dma_read_16(desc + 2);

  if (!(tmd1 & DESC_OWN))
    return;

  tx_length = 0;
  tx_status = 0;
  tx_first = tx_index;
  tx_count = 0;

  for (n = 0; n < tlen; n++)
    {
      desc = desc_addr(0, tx_index + n);
      tmd1 = cpu_dma_read_16(desc + 2);

      if (!(tmd1 & DESC_OWN))
	{
	  tx_status = TMD3_BUFF | TMD3_UFLO;
	  break;
	}

      tx_count++;
      buffer = (uint32_t)(tmd1 & 0xff) << 16 | cpu_dma_read_16(desc);
      count = (0x10000 - cpu_dma_read_16(desc + 4)) & 0x0fff;

      if (count == 0)
	count = 0x1000;

      for (i = 0; i < count; i++)
	if (tx_length < NET_FRAME_MAX)
	  tx_frame[tx_length++] = (unsigned char)mem_byte(buffer + i);


      if (tmd1 & DESC_ENP)
	break;
    }

  if (tx_status == 0 && !(mode & MODE_DTCR))
    {
      buffer = crc32(tx_frame, tx_length, 1);
      tx_frame[tx_length++] = (unsigned char)buffer;
      tx_frame[tx_length++] = (unsigned char)(buffer >> 8);
      tx_frame[tx_length++] = (unsigned char)(buffer >> 16);
      tx_frame[tx_length++] = (unsigned char)(buffer >> 24);
    }

  if (tx_status == 0 && (mode & MODE_COLL))
    tx_status = TMD3_RTRY;

  if (tx_status == 0 && (mode & MODE_LOOP) && !(mode & MODE_INTL)
      && (sim_cfg.faults & FAULT_NO_TRANSCEIVER))
    tx_status = TMD3_LCAR;

  tx_busy = 1;
  tx_done_at = now + 64 + 8 * tx_length;
}


/* The frame has been sent: hand back the descriptors and loop it back */
static void
transmit_complete(void)
{
  uint32_t desc;
  unsigned int tmd1;
  int n, internal, external;


  tx_busy = 0;

  for (n = 0; n < tx_count; n++)
    {
      desc = desc_addr(0, tx_first + n);
      tmd1 = cpu_dma_read_16(desc + 2) & ~DESC_OWN;

      if (n == tx_count - 1 && tx_status)
	{
	  tmd1 |= DESC_ERR;
	  cpu_dma_write_16(desc + 6, tx_status);
	}
      else
	cpu_dma_write_16(desc + 6, 0);

      cpu_dma_write_16(desc + 2, tmd1);
    }

  tx_index += tx_count;

  if (tx_status & TMD3_UFLO)
    csr0 &= ~CSR0_TXON;

  csr0 |= CSR0_TINT;
  internal = (mode & MODE_LOOP) && (mode & MODE_INTL);
  external = (mode & MODE_LOOP) && !(mode & MODE_INTL);

  if (!(tx_status & (TMD3_RTRY | TMD3_BUFF)))
    {
      if (!internal && !(tx_status & TMD3_LCAR))
	net_transmit(tx_frame, tx_length - 4);

      if (!internal
	  && (!sim_cfg.heartbeat || (sim_cfg.faults & FAULT_NO_HEARTBEAT)
	      || (tx_status & TMD3_LCAR)))
	csr0 |= CSR0_CERR;

      if (internal || (external && !(tx_status & TMD3_LCAR)))
	receive(tx_frame, tx_length, 1);
    }

  update_irq();
}


/* The address filter */
static int
address_match(const unsigned char *frame)
{
  uint32_t hash;
  int i;


  if (mode & MODE_PROM)
    return(1);

  if (!(frame[0] & 1))
    return(memcmp(frame, padr, 6) == 0);

  for (i = 0; i < 6; i++)
    if (frame[i] != 0xff)
      break;


  if (i == 6)
    return(1);

  hash = crc32(frame, 6, 0) >> 26;

  return((ladrf[hash >> 4] >> (hash & 15)) & 1);
}


/* Stores a received frame (with its FCS) in the receive ring */
static void
receive(const unsigned char *frame, int length, int looped)
{
  uint32_t desc, buffer, crc;
  unsigned int rmd1, count, i, status;
  int pos, n;


  if (!(csr0 & CSR0_RXON) || length < 18)
    return;

  if (!address_match(frame))
    return;

  desc = desc_addr(1, rx_index);
  rmd1 = cpu_dma_read_16(desc + 2);

  if (!(rmd1 & DESC_OWN))
    {
      csr0 |= CSR0_MISS;
      update_irq();
      return;
    }

  crc = crc32(frame, length - 4, 1);
  status = 0;

  if (frame[length - 4] != (crc & 0xff)
      || frame[length - 3] != ((crc >> 8) & 0xff)
      || frame[length - 2] != ((crc >> 16) & 0xff)
      || frame[length - 1] != ((crc >> 24) & 0xff))
    status = RMD_CRC;

  pos = 0;

  for (n = 0; n < rlen; n++)
    {
      desc = desc_addr(1, rx_index);
      rmd1 = cpu_dma_read_16(desc + 2);
      buffer = (uint32_t)(rmd1 & 0xff) << 16 | cpu_dma_read_16(desc);
      count = (0x10000 - cpu_dma_read_16(desc + 4)) & 0x0fff;

      if (count == 0)
	count = 0x1000;

      for (i = 0; i < count && pos < length; i++)
	mem_put_byte(buffer + i, frame[pos++]);

      rmd1 &= ~(DESC_OWN | DESC_ERR | DESC_STP | DESC_ENP | RMD_FRAM
		| RMD_OFLO | RMD_CRC | RMD_BUFF);

      if (n == 0)
	rmd1 |= DESC_STP;

      rx_index++;

      if (pos >= length)
	{
	  rmd1 |= DESC_ENP | status;

	  if (status)
	    rmd1 |= DESC_ERR;

	  cpu_dma_write_16(desc + 6, (unsigned int)length & 0x0fff);
	  cpu_dma_write_16(desc + 2, rmd1);
	  break;
	}

      if (!(cpu_dma_read_16(desc_addr(1, rx_index) + 2) & DESC_OWN))
	{
	  rmd1 |= DESC_ERR | RMD_BUFF | RMD_OFLO;
	  cpu_dma_write_16(desc + 2, rmd1);
	  break;
	}

      cpu_dma_write_16(desc + 2, rmd1);
    }

  if (!looped)
    led_network_pulse();

  csr0 |= CSR0_RINT;
  update_irq();
}


/* A frame from the network, without its FCS */
void
lance_receive(const unsigned char *frame, int length)
{
  unsigned char buffer[NET_FRAME_MAX + 4];
  uint32_t crc;


  /*
   ** In loopback mode (internal or external) the LANCE receives only its
   ** own transmissions, not frames from the network; the boot ROM's LANCE
   ** self tests run in loopback while other stations' frames arrive.
   */
  if (mode & MODE_LOOP)
    return;

  if (length > NET_FRAME_MAX - 4)
    length = NET_FRAME_MAX - 4;

  memcpy(buffer, frame, (size_t)length);

  while (length < 60)
    buffer[length++] = 0;

  crc = crc32(buffer, length, 1);
  buffer[length++] = (unsigned char)crc;
  buffer[length++] = (unsigned char)(crc >> 8);
  buffer[length++] = (unsigned char)(crc >> 16);
  buffer[length++] = (unsigned char)(crc >> 24);
  receive(buffer, length, 0);
}


/* Runs the initialization and the transmitter up to now */
void
lance_advance(uint64_t now)
{
  if (init_pending && now >= init_done_at)
    {
      init_pending = 0;
      initialize();
      csr0 |= CSR0_IDON;

      if (start_pending)
	{
	  start_pending = 0;
	  start();
	}

      update_irq();
    }

  if (tx_busy && now >= tx_done_at)
    transmit_complete();

  if (!tx_busy && (csr0 & CSR0_TXON) && now >= next_poll)
    {
      next_poll = now + POLL_CYCLES;
      transmit_poll(now);
    }
}
