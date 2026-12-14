/*
**
**  netmon.c - a network monitor for the DECserver 200
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** An example of the SDK's Ethernet library.  It shows each frame the
** unit receives on the console port: its number, source, destination,
** protocol type and length.  It listens to the LAT multicast address and
** the MOP remote console address, and keys change what it receives or
** send a frame:
**
**   ?  help                     s  statistics      c  clear statistics
**   p  promiscuous mode on/off  a  all multicast frames on/off
**   l  the LAT multicast on/off d  the frame display on/off
**   v  send a MOP REQUEST PROGRAM (load hosts answer with a VOLUNTEER)
**   CTRL/R  restart the unit
**
*/

#include "ds200/ds200.h"

#define MOP_LOAD        0x6001
#define MOP_CONSOLE     0x6002
#define LAT             0x6004

int main(void);
static void help(void);
static void show_frame(const unsigned char *, int);
static const char *type_name(unsigned int);
static void show_statistics(void);
static void request_program(void);
static void set_mode(unsigned int);

static const unsigned char lat_multicast[DS200_ETH_ADDRESS_LENGTH] =
  { 0x09, 0x00, 0x2b, 0x00, 0x00, 0x0f };

static const unsigned char console_multicast[DS200_ETH_ADDRESS_LENGTH] =
  { 0xab, 0x00, 0x00, 0x02, 0x00, 0x00 };

static const unsigned char load_multicast[DS200_ETH_ADDRESS_LENGTH] =
  { 0xab, 0x00, 0x00, 0x01, 0x00, 0x00 };

static unsigned long frames;
static unsigned int mode;
static int display, lat;


int
main(void)
{
  const unsigned char *frame;
  unsigned char address[DS200_ETH_ADDRESS_LENGTH];
  int c, length;


  ds200_printf("\r\n\r\nDECserver 200 network monitor\r\n");

  if (ds200_eth_init(NULL, 0) != 0)
    {
      ds200_printf("The LANCE did not initialize.\r\n");
      ds200_delay_ticks(300);
      return(0);
    }

  ds200_eth_add_multicast(lat_multicast);
  ds200_eth_add_multicast(console_multicast);
  ds200_eth_address(address);
  ds200_printf("Station address %02x-%02x-%02x-%02x-%02x-%02x\r\n",
	       address[0], address[1], address[2], address[3], address[4],
	       address[5]);
  display = 1;
  lat = 1;
  help();

  while (1)
    {
      length = ds200_eth_peek(&frame);

      if (length > 0)
	{
	  frames++;

	  if (display)
	    show_frame(frame, length);

	  ds200_eth_release();
	}

      if (!ds200_kbhit())
	continue;

      c = ds200_getc() & 0x7f;

      if (c == 0x12)
	break;

      switch (c)
	{
	case '?':
	  help();
	  break;

	case 's':
	  show_statistics();
	  break;

	case 'c':
	  ds200_eth_clear_statistics();
	  frames = 0;
	  ds200_printf("Statistics cleared.\r\n");
	  break;

	case 'p':
	  set_mode(mode ^ DS200_ETH_PROMISCUOUS);
	  break;

	case 'a':
	  set_mode(mode ^ DS200_ETH_ALL_MULTICAST);
	  break;

	case 'l':
	  lat = !lat;

	  if (lat)
	    ds200_eth_add_multicast(lat_multicast);
	  else
	    ds200_eth_remove_multicast(lat_multicast);

	  ds200_printf("LAT multicast %s.\r\n", lat ? "on" : "off");
	  break;

	case 'd':
	  display = !display;
	  ds200_printf("Display %s.\r\n", display ? "on" : "off");
	  break;

	case 'v':
	  request_program();
	  break;

	default:
	  break;
	}
    }

  ds200_eth_stop();
  ds200_printf("\r\nRestarting.\r\n");
  ds200_delay_ticks(10);

  return(0);
}


static void
help(void)
{
  ds200_printf("\r\n?  help                      s  statistics\r\n"
	       "p  promiscuous mode on/off   a  all multicast frames on/off\r\n"
	       "l  LAT multicast on/off      d  frame display on/off\r\n"
	       "c  clear statistics          v  send a MOP REQUEST PROGRAM\r\n"
	       "CTRL/R  restart the unit\r\n\r\n");
}


/* One line per frame: number, source, destination, type, length */
static void
show_frame(const unsigned char *frame, int length)
{
  unsigned int type;


  type = ds200_eth_type(frame);
  ds200_printf("%6lu %02x-%02x-%02x-%02x-%02x-%02x > "
	       "%02x-%02x-%02x-%02x-%02x-%02x %04x %-12s %4d",
	       frames, frame[6], frame[7], frame[8], frame[9], frame[10],
	       frame[11], frame[0], frame[1], frame[2], frame[3], frame[4],
	       frame[5], type, type_name(type), length);

  if ((type == MOP_LOAD || type == MOP_CONSOLE) && length > 16)
    ds200_printf("  code %d", frame[16]);

  ds200_puts("\r\n");
}


static const char *
type_name(unsigned int type)
{
  if (type <= 1500)
    return("802.3");

  switch (type)
    {
    case 0x0800:
      return("IP");

    case 0x0806:
      return("ARP");

    case MOP_LOAD:
      return("MOP load");

    case MOP_CONSOLE:
      return("MOP console");

    case 0x6003:
      return("DECnet");

    case LAT:
      return("LAT");

    case 0x86dd:
      return("IPv6");

    case 0x9000:
      return("loopback");

    default:
      break;
    }

  return("");
}


static void
show_statistics(void)
{
  const struct ds200_eth_statistics *s;


  s = ds200_eth_statistics();
  ds200_printf("\r\nReceived   %lu frames, %lu bytes; %lu filtered out\r\n",
	       s->rx_frames, s->rx_bytes, s->rx_filtered);
  ds200_printf("  errors   CRC %lu, framing %lu, overflow %lu, buffer %lu,"
	       " missed %lu\r\n", s->rx_crc, s->rx_framing, s->rx_overflow,
	       s->rx_buffer, s->rx_missed);
  ds200_printf("Sent       %lu frames, %lu bytes; deferred %lu, "
	       "collisions %lu + %lu\r\n", s->tx_frames, s->tx_bytes,
	       s->tx_deferred, s->tx_one_collision, s->tx_more_collisions);
  ds200_printf("  errors   retries %lu, late collisions %lu, carrier %lu,"
	       " underflow %lu, buffer %lu, timeouts %lu\r\n", s->tx_retry,
	       s->tx_late_collision, s->tx_carrier, s->tx_underflow,
	       s->tx_buffer, s->tx_timeout);
  ds200_printf("LANCE      heartbeat %lu, babble %lu, memory errors %lu,"
	       " restarts %lu\r\n\r\n", s->heartbeat, s->babble,
	       s->memory_errors, s->restarts);
}


/*
** A MOP REQUEST PROGRAM to the load assistance multicast address, as the
** boot ROM sends it, asking for NETMON; load hosts that have it answer
** with an ASSISTANCE VOLUNTEER (MOP load, code 3) to this station.
*/
static void
request_program(void)
{
  static const unsigned char message[] = {
    8,				/* REQUEST PROGRAM */
    1,				/* device type */
    1,				/* format version */
    2,				/* program type: operating system */
    6, 'N', 'E', 'T', 'M', 'O', 'N',	/* software ID */
    0,				/* processor: system */
    0x90, 0x01, 1, 1,		/* datalink type: Ethernet */
    0x91, 0x01, 2, 0xee, 0x05	/* datalink buffer size: 1518 */
  };
  unsigned char frame[DS200_ETH_MIN_LENGTH];
  int i;


  ds200_eth_header(frame, load_multicast, MOP_LOAD);
  frame[14] = sizeof(message);
  frame[15] = 0;

  for (i = 0; i < (int)sizeof(message); i++)
    frame[16 + i] = message[i];

  if (ds200_eth_send(frame, 16 + (int)sizeof(message)) == 0)
    ds200_printf("REQUEST PROGRAM sent.\r\n");
  else
    ds200_printf("REQUEST PROGRAM not sent.\r\n");
}


static void
set_mode(unsigned int new_mode)
{
  mode = new_mode;
  ds200_eth_set_mode(mode);
  ds200_printf("Promiscuous mode %s, all multicast frames %s.\r\n",
	       (mode & DS200_ETH_PROMISCUOUS) ? "on" : "off",
	       (mode & DS200_ETH_ALL_MULTICAST) ? "on" : "off");
}
