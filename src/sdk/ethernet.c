/*
**
**  ethernet.c - Ethernet through the Am7990 LANCE, polled
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The LANCE works from an initialization block and two rings of
** descriptors in RAM, all of which it reads and writes by DMA.  Each
** receive descriptor owns a buffer big enough for a whole frame, so a
** frame never spans buffers; frames to send are copied into the buffer
** of the next free transmit descriptor and padded to the minimum length.
** The LANCE's interrupt is left disabled: ds200_eth_poll(), which the
** other functions call, reads CSR0, counts and clears its events, and
** restarts the LANCE when it has stopped its transmitter or receiver.
**
** CSR3 is BSWP, as in DEC's firmware, so frame data is in memory in
** network order; the init block and the descriptors are 16-bit words.
** The register address port is left at CSR0 at all times.
**
** The ring sizes may be changed with -DETH_RX_LOG2=n and -DETH_TX_LOG2=n
** when the library is compiled (n from 0 to 7: 2^n descriptors).
**
*/

#include "ds200/ds200.h"

#ifndef ETH_RX_LOG2
#define ETH_RX_LOG2     4
#endif

#ifndef ETH_TX_LOG2
#define ETH_TX_LOG2     2
#endif

#define RX_COUNT        (1 << ETH_RX_LOG2)
#define TX_COUNT        (1 << ETH_TX_LOG2)

/* A whole frame with its FCS, rounded up to an even length */
#define BUFFER_SIZE     1520
#define FCS_LENGTH      4

/* CSR0 polls while waiting for IDON (it takes about 10 us) */
#define INIT_POLLS      10000

/* Polls while waiting for a transmit descriptor (about half a second) */
#define TX_POLLS        100000L

#define CSR0_EVENTS     (LANCE_CSR0_BABL | LANCE_CSR0_CERR | LANCE_CSR0_MISS \
                         | LANCE_CSR0_MERR | LANCE_CSR0_RINT | LANCE_CSR0_TINT \
                         | LANCE_CSR0_IDON)

static int start(void);
static void stop(void);
static void set_filter(void);
static unsigned long lance_address(const volatile void *);
static void rx_recycle(volatile struct lance_descriptor *);
static void tx_complete(void);
static int multicast_wanted(const unsigned char *);
int ds200_eth_init(const unsigned char *, unsigned int);
void ds200_eth_stop(void);
int ds200_eth_set_mode(unsigned int);
void ds200_eth_address(unsigned char *);
int ds200_eth_add_multicast(const unsigned char *);
int ds200_eth_remove_multicast(const unsigned char *);
int ds200_eth_send(const void *, int);
int ds200_eth_poll(void);
int ds200_eth_peek(const unsigned char **);
void ds200_eth_release(void);
int ds200_eth_receive(void *, int);
void ds200_eth_header(unsigned char *, const unsigned char *, unsigned int);
unsigned int ds200_eth_type(const unsigned char *);
const struct ds200_eth_statistics *ds200_eth_statistics(void);
void ds200_eth_clear_statistics(void);


static volatile struct lance_init_block init_block
  __attribute__((aligned(8)));
static volatile struct lance_descriptor rx_ring[RX_COUNT]
  __attribute__((aligned(8)));
static volatile struct lance_descriptor tx_ring[TX_COUNT]
  __attribute__((aligned(8)));
static unsigned char rx_buffers[RX_COUNT][BUFFER_SIZE]
  __attribute__((aligned(2)));
static unsigned char tx_buffers[TX_COUNT][BUFFER_SIZE]
  __attribute__((aligned(2)));

static unsigned char station[DS200_ETH_ADDRESS_LENGTH];
static unsigned char multicast[DS200_ETH_MULTICAST_MAX]
  [DS200_ETH_ADDRESS_LENGTH];
static int multicast_count, running, rx_next, rx_held, tx_next, tx_done,
  tx_pending;
static unsigned int mode_flags;
static struct ds200_eth_statistics statistics;


/* The address of a variable as the LANCE sees it (A0-A23) */
static unsigned long
lance_address(const volatile void *p)
{
  return((unsigned long)p & 0xffffff);
}


/*
** Sets up the init block and the rings and starts the LANCE.  Returns 0,
** or -1 if the LANCE did not complete its initialization.
*/
static int
start(void)
{
  unsigned long address;
  unsigned short csr0;
  int i;


  stop();
  init_block.mode =
    (mode_flags & DS200_ETH_PROMISCUOUS) ? LANCE_MODE_PROM : 0;

  for (i = 0; i < DS200_ETH_ADDRESS_LENGTH; i += 2)
    {
      init_block.padr[i] = station[i + 1];
      init_block.padr[i + 1] = station[i];
    }

  set_filter();
  address = lance_address(rx_ring);
  init_block.rdra_low = (unsigned short)address;
  init_block.rlen_rdra_high =
    (unsigned short)(ETH_RX_LOG2 << 13 | (address >> 16 & 0xff));
  address = lance_address(tx_ring);
  init_block.tdra_low = (unsigned short)address;
  init_block.tlen_tdra_high =
    (unsigned short)(ETH_TX_LOG2 << 13 | (address >> 16 & 0xff));

  for (i = 0; i < RX_COUNT; i++)
    {
      address = lance_address(rx_buffers[i]);
      rx_ring[i].address_low = (unsigned short)address;
      rx_ring[i].address_high = (unsigned char)(address >> 16);
      rx_recycle(&rx_ring[i]);
    }

  for (i = 0; i < TX_COUNT; i++)
    {
      address = lance_address(tx_buffers[i]);
      tx_ring[i].address_low = (unsigned short)address;
      tx_ring[i].address_high = (unsigned char)(address >> 16);
      tx_ring[i].flags = 0;
      tx_ring[i].byte_count = 0;
      tx_ring[i].message_count = 0;
    }

  rx_next = 0;
  rx_held = 0;
  tx_next = 0;
  tx_done = 0;
  tx_pending = 0;

  /* CSR1-3 can be written only while the LANCE is stopped. */
  address = lance_address(&init_block);
  DS200_LANCE_RAP = LANCE_CSR3;
  DS200_LANCE_RDP = LANCE_CSR3_BSWP;
  DS200_LANCE_RAP = LANCE_CSR1;
  DS200_LANCE_RDP = (unsigned short)address;
  DS200_LANCE_RAP = LANCE_CSR2;
  DS200_LANCE_RDP = (unsigned short)(address >> 16 & 0xff);
  DS200_LANCE_RAP = LANCE_CSR0;
  DS200_LANCE_RDP = LANCE_CSR0_INIT;

  for (i = 0; i < INIT_POLLS; i++)
    {
      csr0 = DS200_LANCE_RDP;

      if (csr0 & LANCE_CSR0_IDON)
	break;
    }

  if (i == INIT_POLLS)
    {
      stop();
      return(-1);
    }

  DS200_LANCE_RDP = LANCE_CSR0_IDON | LANCE_CSR0_STRT;
  running = 1;

  return(0);
}


static void
stop(void)
{
  DS200_LANCE_RAP = LANCE_CSR0;
  DS200_LANCE_RDP = LANCE_CSR0_STOP;
  running = 0;
}


/*
** The logical address filter: a multicast frame passes when the bit
** chosen by the top six bits of the CRC of its destination is set.  The
** CRC is the Ethernet CRC-32 (bits least significant first, not
** complemented).  Several addresses can share a bit, so received
** multicast frames are checked again against the list.
*/
static void
set_filter(void)
{
  unsigned long crc;
  unsigned short filter[4];
  int i, j, bit;


  for (i = 0; i < 4; i++)
    filter[i] = (mode_flags & (DS200_ETH_PROMISCUOUS
			       | DS200_ETH_ALL_MULTICAST)) ? 0xffff : 0;

  for (i = 0; i < multicast_count; i++)
    {
      crc = 0xfffffffful;

      for (j = 0; j < DS200_ETH_ADDRESS_LENGTH; j++)
	{
	  crc ^= multicast[i][j];

	  for (bit = 0; bit < 8; bit++)
	    if (crc & 1)
	      crc = crc >> 1 ^ 0xedb88320ul;
	    else
	      crc >>= 1;
	}

      bit = (int)(crc >> 26);
      filter[bit >> 4] |= (unsigned short)(1 << (bit & 15));
    }

  for (i = 0; i < 4; i++)
    init_block.ladrf[i] = filter[i];
}


/* Gives a receive descriptor back to the LANCE */
static void
rx_recycle(volatile struct lance_descriptor *d)
{
  d->byte_count = -BUFFER_SIZE;
  d->message_count = 0;
  d->flags = LANCE_DESC_OWN;
}


/* Counts the frames the LANCE has finished sending */
static void
tx_complete(void)
{
  volatile struct lance_descriptor *d;
  unsigned char flags;
  unsigned short status;


  while (tx_pending > 0)
    {
      d = &tx_ring[tx_done];
      flags = d->flags;

      if (flags & LANCE_DESC_OWN)
	break;

      status = d->message_count;

      if (flags & LANCE_DESC_ERR)
	{
	  if (status & LANCE_TMD3_RTRY)
	    statistics.tx_retry++;

	  if (status & LANCE_TMD3_LCOL)
	    statistics.tx_late_collision++;

	  if (status & LANCE_TMD3_LCAR)
	    statistics.tx_carrier++;

	  if (status & LANCE_TMD3_UFLO)
	    statistics.tx_underflow++;

	  if (status & LANCE_TMD3_BUFF)
	    statistics.tx_buffer++;
	}
      else
	{
	  statistics.tx_frames++;
	  statistics.tx_bytes += (unsigned long)-d->byte_count;
	}

      if (flags & LANCE_TX_DEF)
	statistics.tx_deferred++;

      if (flags & LANCE_TX_ONE)
	statistics.tx_one_collision++;

      if (flags & LANCE_TX_MORE)
	statistics.tx_more_collisions++;

      tx_done = (tx_done + 1) & (TX_COUNT - 1);
      tx_pending--;
    }
}


/* Whether a multicast destination is one we asked for */
static int
multicast_wanted(const unsigned char *destination)
{
  int i;


  if (mode_flags & (DS200_ETH_PROMISCUOUS | DS200_ETH_ALL_MULTICAST))
    return(1);

  for (i = 0; i < DS200_ETH_ADDRESS_LENGTH; i++)
    if (destination[i] != 0xff)
      break;


  if (i == DS200_ETH_ADDRESS_LENGTH)
    return(1);

  for (i = 0; i < multicast_count; i++)
    if (memcmp(destination, multicast[i], DS200_ETH_ADDRESS_LENGTH) == 0)
      return(1);

  return(0);
}


/*
** Starts the Ethernet.  address is the station address to use, or NULL
** for the one in the address PROM; flags are DS200_ETH_PROMISCUOUS and
** DS200_ETH_ALL_MULTICAST.  The multicast list and the statistics are
** cleared.  Returns 0, or -1 if the LANCE did not initialize.
*/
int
ds200_eth_init(const unsigned char *address, unsigned int flags)
{
  if (address != NULL)
    memcpy(station, address, DS200_ETH_ADDRESS_LENGTH);
  else
    ds200_ethernet_address(station);

  mode_flags = flags;
  multicast_count = 0;
  memset(&statistics, 0, sizeof(statistics));

  return(start());
}


void
ds200_eth_stop(void)
{
  stop();
}


/* Changes the flags, restarting the LANCE; frames waiting are lost. */
int
ds200_eth_set_mode(unsigned int flags)
{
  mode_flags = flags;
  return(start());
}


/* The station address in use */
void
ds200_eth_address(unsigned char *address)
{
  memcpy(address, station, DS200_ETH_ADDRESS_LENGTH);
}


/*
** Adds a multicast address to receive.  The LANCE is restarted if it is
** running, and frames waiting are lost.  Returns 0, or -1 if the address
** is not a multicast address or the list is full.
*/
int
ds200_eth_add_multicast(const unsigned char *address)
{
  int i;


  if (!(address[0] & 1))
    return(-1);

  for (i = 0; i < multicast_count; i++)
    if (memcmp(address, multicast[i], DS200_ETH_ADDRESS_LENGTH) == 0)
      return(0);

  if (multicast_count == DS200_ETH_MULTICAST_MAX)
    return(-1);

  memcpy(multicast[multicast_count], address, DS200_ETH_ADDRESS_LENGTH);
  multicast_count++;

  if (!running)
    return(0);

  return(start());
}


/* Removes a multicast address; returns 0, or -1 if it was not there. */
int
ds200_eth_remove_multicast(const unsigned char *address)
{
  int i;


  for (i = 0; i < multicast_count; i++)
    if (memcmp(address, multicast[i], DS200_ETH_ADDRESS_LENGTH) == 0)
      break;


  if (i == multicast_count)
    return(-1);

  multicast_count--;

  while (i < multicast_count)
    {
      memcpy(multicast[i], multicast[i + 1], DS200_ETH_ADDRESS_LENGTH);
      i++;
    }

  if (!running)
    return(0);

  return(start());
}


/*
** Sends a frame: destination, source, type and data, 14 to 1514 bytes,
** without the FCS.  Frames shorter than 60 bytes are padded with zeros.
** Waits for a free transmit descriptor if all are in use.  Returns 0
** when the frame is queued, or -1 if it could not be (a bad length, the
** Ethernet not started, or no descriptor freed in about half a second,
** after which the LANCE is restarted).
*/
int
ds200_eth_send(const void *frame, int length)
{
  volatile struct lance_descriptor *d;
  long polls;
  int padded;


  if (!running || length < DS200_ETH_HEADER_LENGTH
      || length > DS200_ETH_MAX_LENGTH)
    return(-1);

  ds200_eth_poll();
  polls = 0;

  while (tx_pending == TX_COUNT)
    {
      if (++polls == TX_POLLS)
	{
	  statistics.tx_timeout++;
	  statistics.restarts++;
	  start();
	  return(-1);
	}

      ds200_eth_poll();
    }

  d = &tx_ring[tx_next];
  memcpy(tx_buffers[tx_next], frame, length);
  padded = length;

  if (padded < DS200_ETH_MIN_LENGTH)
    {
      memset(tx_buffers[tx_next] + padded, 0,
	     (DS200_ETH_MIN_LENGTH - padded));
      padded = DS200_ETH_MIN_LENGTH;
    }

  d->byte_count = (short)-padded;
  d->message_count = 0;
  d->flags = LANCE_DESC_OWN | LANCE_DESC_STP | LANCE_DESC_ENP;
  tx_next = (tx_next + 1) & (TX_COUNT - 1);
  tx_pending++;
  DS200_LANCE_RDP = LANCE_CSR0_TDMD;

  return(0);
}


/*
** Handles the LANCE's events: counts and clears them, restarts the
** LANCE after a memory error or when its receiver or transmitter has
** stopped, and counts the frames sent.  Returns nonzero if a received
** frame is waiting.
*/
int
ds200_eth_poll(void)
{
  unsigned short csr0;


  if (!running)
    return(0);

  csr0 = DS200_LANCE_RDP;

  if (csr0 & CSR0_EVENTS)
    DS200_LANCE_RDP = csr0 & CSR0_EVENTS;

  if (csr0 & LANCE_CSR0_BABL)
    statistics.babble++;

  if (csr0 & LANCE_CSR0_CERR)
    statistics.heartbeat++;

  if (csr0 & LANCE_CSR0_MISS)
    statistics.rx_missed++;

  tx_complete();

  if (csr0 & LANCE_CSR0_MERR)
    statistics.memory_errors++;

  if ((csr0 & LANCE_CSR0_MERR)
      || (csr0 & (LANCE_CSR0_RXON | LANCE_CSR0_TXON))
      != (LANCE_CSR0_RXON | LANCE_CSR0_TXON))
    {
      statistics.restarts++;
      start();
      return(0);
    }

  return(!(rx_ring[rx_next].flags & LANCE_DESC_OWN));
}


/*
** Looks at the next received frame without copying it: sets *frame to
** it and returns its length (without the FCS), or returns 0 if there is
** none.  The frame stays in its buffer, and is returned again, until
** ds200_eth_release().  Frames received with errors, and multicast
** frames that passed the LANCE's filter but are not on the list, are
** counted and dropped here.
*/
int
ds200_eth_peek(const unsigned char **frame)
{
  volatile struct lance_descriptor *d;
  unsigned char flags;
  int length;


  ds200_eth_poll();

  while (running)
    {
      d = &rx_ring[rx_next];
      flags = d->flags;

      if (flags & LANCE_DESC_OWN)
	return(0);

      length = (d->message_count & LANCE_RMD3_MCNT) - FCS_LENGTH;
      *frame = rx_buffers[rx_next];

      if (rx_held)
	return(length);

      if (flags & LANCE_DESC_ERR
	  || (flags & (LANCE_DESC_STP | LANCE_DESC_ENP))
	  != (LANCE_DESC_STP | LANCE_DESC_ENP)
	  || length < DS200_ETH_HEADER_LENGTH)
	{
	  if (flags & LANCE_RX_CRC)
	    statistics.rx_crc++;

	  if (flags & LANCE_RX_FRAM)
	    statistics.rx_framing++;

	  if (flags & LANCE_RX_OFLO)
	    statistics.rx_overflow++;

	  if (flags & LANCE_RX_BUFF)
	    statistics.rx_buffer++;

	  rx_recycle(d);
	  rx_next = (rx_next + 1) & (RX_COUNT - 1);
	  continue;
	}

      if (((*frame)[0] & 1) && !multicast_wanted(*frame))
	{
	  statistics.rx_filtered++;
	  rx_recycle(d);
	  rx_next = (rx_next + 1) & (RX_COUNT - 1);
	  continue;
	}

      rx_held = 1;
      statistics.rx_frames++;
      statistics.rx_bytes += (unsigned long)length;

      return(length);
    }

  return(0);
}


/* Gives the frame returned by ds200_eth_peek() back to the LANCE */
void
ds200_eth_release(void)
{
  if (!running || !rx_held)
    return;

  rx_held = 0;
  rx_recycle(&rx_ring[rx_next]);
  rx_next = (rx_next + 1) & (RX_COUNT - 1);
}


/*
** Copies the next received frame into buffer, at most size bytes, and
** returns its whole length (which may be more than size), or 0 if no
** frame is waiting.
*/
int
ds200_eth_receive(void *buffer, int size)
{
  const unsigned char *frame;
  int length;


  length = ds200_eth_peek(&frame);

  if (length == 0)
    return(0);

  memcpy(buffer, frame, (length < size ? length : size));
  ds200_eth_release();

  return(length);
}


/*
** Fills in a frame's header: the destination, the station address as
** the source, and the protocol type.
*/
void
ds200_eth_header(unsigned char *frame, const unsigned char *destination,
		 unsigned int type)
{
  memcpy(frame, destination, DS200_ETH_ADDRESS_LENGTH);
  memcpy(frame + DS200_ETH_ADDRESS_LENGTH, station, DS200_ETH_ADDRESS_LENGTH);
  frame[12] = (unsigned char)(type >> 8);
  frame[13] = (unsigned char)type;
}


/* A frame's protocol type (or 802.3 length) */
unsigned int
ds200_eth_type(const unsigned char *frame)
{
  return((unsigned int)frame[12] << 8 | frame[13]);
}


const struct ds200_eth_statistics *
ds200_eth_statistics(void)
{
  ds200_eth_poll();
  return(&statistics);
}


void
ds200_eth_clear_statistics(void)
{
  memset(&statistics, 0, sizeof(statistics));
}
