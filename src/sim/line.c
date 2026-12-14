/*
**
**  line.c - ds200sim: what the serial ports are connected to
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** Each of the eight ports can be connected to one of these backends:
**
**   stdio     the simulator's standard input and output (one port only);
**             when standard input is a terminal it is put in raw mode,
**             and CTRL-] followed by q quits the simulator
**   tcp:PORT  a TCP listener on 127.0.0.1:PORT, raw bytes, one client
**   pty       a pseudo-terminal created with posix_openpt(); its name is
**             printed
**   loopback  a loopback connector: transmit data back to receive data,
**             RTS to CTS, DTR to DSR and DCD, DSRS to SMI and RI (the
**             DUART simulates the looped line itself)
**   serial:DEVICE[,local]
**             a serial device of the host, such as /dev/ttyUSB0, opened
**             exclusively and in raw mode; see below
**
** The DUARTs take received characters from here at the line's speed and
** give transmitted ones; this module moves them to and from the host
** without blocking.  A port counts as connected (CTS, and DSR and DCD on
** the modem build) while stdio is open, a TCP client is connected, or
** the pseudo-terminal exists.
**
** A serial device takes the speed, character size, parity and stop bits
** that the firmware gives the port's DUART channel (line_format()), the
** nearest standard rate when the host has no exact one.  DTR follows the
** modem control gate array and RTS the DUART's output pin; the device's
** CTS, DSR, DCD and RI are polled and passed to the board, unless the
** port is "local" or the device has no modem control lines, when they
** count as asserted (RI as not).  Breaks pass both ways: one received
** arrives here as LINE_RX_BREAK, marked by the line discipline (PARMRK),
** and a character received with an error (the device cannot say which)
** goes to the DUART as one with a framing error, so that autobaud sees
** what it would on a real line.  A new format is reported once it has
** held for a quarter of a simulated second (the self test and autobaud
** change it often).
** The DUART holds its transmitter while the device has not taken what was
** sent (line_tx_busy()), as it would for CTS, so that a simulator running
** faster than the line loses nothing.
**
*/

#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

#include "sim.h"

#define BUFFER_SIZE     4096
#define ESCAPE_CHAR     0x1d
#define TX_HOLD         16
#define SETTLE_POLLS    250

struct line
{
  int kind, in_fd, out_fd, listen_fd, connected, escape;
  unsigned short rx[BUFFER_SIZE];
  unsigned char tx[BUFFER_SIZE];
  int rx_head, rx_count, tx_count;

  /* A serial device */
  char *device;
  int local, modem_ok, signals, mark, rts, dtr, breaking, saved_ok;
  int rx_rate, tx_rate, bits, parity, stop2, format_dirty, applied, settle;
  int shown_rate, shown_bits, shown_parity, shown_stop2;
  struct termios saved;
};

/* The standard rates a serial device can be set to */
struct speed
{
  int rate;
  speed_t code;
};

int line_parse(const char *, struct sim_line_spec *);
static void restore_terminal(void);
static int open_stdio(struct line *);
static int open_tcp(struct line *, int, int);
static int open_pty(struct line *, int);
static int open_serial(struct line *, int, const struct sim_line_spec *);
static const struct speed *nearest_speed(int);
static void apply_format(struct line *);
static void show_format(int);
static void apply_modem(struct line *);
static void poll_modem(int);
static void serial_lost(int);
int line_open(int, const struct sim_line_spec *);
static void inputs_changed(int);
static void set_connected(int, int);
static void flush_tx(int);
static void rx_put(struct line *, int);
static void read_input(int);
void line_poll(void);
int line_rx_ready(int);
int line_rx_get(int);
void line_tx_put(int, int);
int line_tx_busy(int);
int line_signal(int, int);
int line_loopback(int);
void line_format(int, int, int, int, int, int);
void line_break(int, int);
void line_set_rts(int, int);
void line_set_dtr(int, int);
void line_close_all(void);

static struct line lines[8];
static struct termios saved_termios;
static int termios_saved;

static const struct speed speeds[] = {
  {50, B50}, {75, B75}, {110, B110}, {134, B134}, {150, B150},
  {200, B200}, {300, B300}, {600, B600}, {1200, B1200}, {1800, B1800},
  {2400, B2400}, {4800, B4800}, {9600, B9600}, {19200, B19200},
  {38400, B38400}
};


/* Parses a backend: stdio, tcp:PORT, pty, loopback, serial:DEVICE or none */
int
line_parse(const char *text, struct sim_line_spec *spec)
{
  const char *device, *comma;
  char *end;
  long port;
  size_t length;


  spec->tcp_port = 0;
  spec->local = 0;
  spec->device = NULL;

  if (strcmp(text, "stdio") == 0)
    spec->kind = LINE_STDIO;
  else if (strcmp(text, "pty") == 0)
    spec->kind = LINE_PTY;
  else if (strcmp(text, "none") == 0)
    spec->kind = LINE_NONE;
  else if (strcmp(text, "loopback") == 0)
    spec->kind = LINE_LOOPBACK;
  else if (strncmp(text, "tcp:", 4) == 0)
    {
      port = strtol(text + 4, &end, 10);

      if (*end != '\0' || port < 1 || port > 65535)
	return(-1);

      spec->kind = LINE_TCP;
      spec->tcp_port = (int)port;
    }
  else if (strncmp(text, "serial:", 7) == 0)
    {
      device = text + 7;
      comma = strrchr(device, ',');
      length = strlen(device);

      if (comma != NULL)
	{
	  if (strcmp(comma + 1, "local") != 0)
	    return(-1);

	  spec->local = 1;
	  length = (size_t)(comma - device);
	}

      if (length == 0)
	return(-1);

      spec->device = malloc(length + 1);

      if (spec->device == NULL)
	return(-1);

      memcpy(spec->device, device, length);
      spec->device[length] = '\0';
      spec->kind = LINE_SERIAL;
    }
  else
    return(-1);

  return(0);
}


static void
restore_terminal(void)
{
  if (termios_saved)
    {
      tcsetattr(0, TCSANOW, &saved_termios);
      termios_saved = 0;
    }
}


/* Standard input and output; raw mode when the input is a terminal */
static int
open_stdio(struct line *l)
{
  struct termios raw;


  l->in_fd = 0;
  l->out_fd = 1;
  l->connected = 1;

  if (isatty(0) && tcgetattr(0, &saved_termios) == 0)
    {
      termios_saved = 1;
      atexit(restore_terminal);
      raw = saved_termios;
      raw.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR
		       | IGNCR | ICRNL | IXON);
      raw.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
      raw.c_cflag &= ~(CSIZE | PARENB);
      raw.c_cflag |= CS8;
      raw.c_cc[VMIN] = 1;
      raw.c_cc[VTIME] = 0;
      tcsetattr(0, TCSANOW, &raw);
      sim_message("console on this terminal; CTRL-] then q quits");
    }

  return(0);
}


/* A listener on 127.0.0.1; the client is accepted by line_poll() */
static int
open_tcp(struct line *l, int port, int tcp_port)
{
  struct sockaddr_in sin;
  int one;


  l->listen_fd = socket(AF_INET, SOCK_STREAM, 0);

  if (l->listen_fd < 0)
    {
      sim_message("port %d: socket: %s", port + 1, strerror(errno));
      return(-1);
    }

  one = 1;
  setsockopt(l->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  memset(&sin, 0, sizeof(sin));
  sin.sin_family = AF_INET;
  sin.sin_port = htons((uint16_t)tcp_port);
  sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  if (bind(l->listen_fd, (struct sockaddr *)&sin, sizeof(sin)) < 0
      || listen(l->listen_fd, 1) < 0)
    {
      sim_message("port %d: cannot listen on 127.0.0.1:%d: %s", port + 1,
		  tcp_port, strerror(errno));
      close(l->listen_fd);
      l->listen_fd = -1;
      return(-1);
    }

  fcntl(l->listen_fd, F_SETFL, fcntl(l->listen_fd, F_GETFL) | O_NONBLOCK);
  sim_message("port %d: listening on 127.0.0.1:%d", port + 1, tcp_port);

  return(0);
}


/* A new pseudo-terminal; the other side is for the user's program */
static int
open_pty(struct line *l, int port)
{
  struct termios raw;
  char *name;
  int fd;


  fd = posix_openpt(O_RDWR | O_NOCTTY);

  if (fd < 0 || grantpt(fd) < 0 || unlockpt(fd) < 0)
    {
      sim_message("port %d: cannot create a pseudo-terminal: %s", port + 1,
		  strerror(errno));
      return(-1);
    }

  if (tcgetattr(fd, &raw) == 0)
    {
      raw.c_iflag = 0;
      raw.c_oflag = 0;
      raw.c_lflag = 0;
      raw.c_cflag = CS8 | CREAD | CLOCAL;
      tcsetattr(fd, TCSANOW, &raw);
    }

  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  name = ptsname(fd);
  l->in_fd = fd;
  l->out_fd = fd;
  l->connected = 1;
  sim_message("port %d: pseudo-terminal %s", port + 1,
	      name != NULL ? name : "?");

  return(0);
}


/*
** A serial device of the host: opened without waiting for DCD and without
** becoming the controlling terminal, taken exclusively, and set raw with
** breaks marked in the input.  The character format is the DUART's.
*/
static int
open_serial(struct line *l, int port, const struct sim_line_spec *spec)
{
  int fd, bits;


  l->device = spec->device;
  l->local = spec->local;
  fd = open(spec->device, O_RDWR | O_NOCTTY | O_NONBLOCK);

  if (fd < 0)
    {
      sim_message("port %d: cannot open %s: %s", port + 1, spec->device,
		  strerror(errno));
      return(-1);
    }

  if (!isatty(fd) || tcgetattr(fd, &l->saved) < 0)
    {
      sim_message("port %d: %s is not a serial device", port + 1,
		  spec->device);
      close(fd);
      return(-1);
    }

#if defined(TIOCEXCL)

  if (ioctl(fd, TIOCEXCL) < 0)
    {
      sim_message("port %d: cannot take %s for exclusive use: %s", port + 1,
		  spec->device, strerror(errno));
      close(fd);
      return(-1);
    }

#endif

  l->saved_ok = 1;
  l->in_fd = fd;
  l->out_fd = fd;
  l->connected = 1;
  l->mark = 0;
  l->modem_ok = ioctl(fd, TIOCMGET, &bits) == 0;
  l->signals = 0;
  l->applied = 0;
  l->format_dirty = 1;
  l->shown_rate = 0;

  if (sim_cfg.dec423)
    l->dtr = 1;

  apply_format(l);
  apply_modem(l);
  sim_message("port %d: serial device %s%s", port + 1, spec->device,
	      spec->local ? ", modem inputs ignored" : "");

  if (!l->modem_ok && !l->local)
    sim_message("port %d: %s has no modem control lines; its inputs are "
		"taken as asserted", port + 1, spec->device);

  poll_modem(port);

  return(0);
}


/* The standard rate nearest to a rate, by ratio */
static const struct speed *
nearest_speed(int rate)
{
  const struct speed *best;
  double ratio, best_ratio;
  size_t i;


  best = &speeds[0];
  best_ratio = 0;

  for (i = 0; i < sizeof(speeds) / sizeof(speeds[0]); i++)
    {
      ratio = (double)speeds[i].rate / rate;

      if (ratio > 1)
	ratio = 1 / ratio;

      if (ratio > best_ratio)
	{
	  best_ratio = ratio;
	  best = &speeds[i];
	}
    }

  return(best);
}


/* Gives a serial device the character format the DUART has */
static void
apply_format(struct line *l)
{
  struct termios t;


  if (!l->format_dirty || l->in_fd < 0 || l->rx_rate == 0)
    return;

  l->format_dirty = 0;
  memset(&t, 0, sizeof(t));
  t.c_iflag = INPCK | PARMRK;
  t.c_oflag = 0;
  t.c_lflag = 0;
  t.c_cflag = CREAD | CLOCAL | HUPCL;
  t.c_cc[VMIN] = 1;
  t.c_cc[VTIME] = 0;

  switch (l->bits)
    {
    case 5:
      t.c_cflag |= CS5;
      break;

    case 6:
      t.c_cflag |= CS6;
      break;

    case 7:
      t.c_cflag |= CS7;
      break;

    default:
      t.c_cflag |= CS8;
      break;
    }

  switch (l->parity)
    {
    case LINE_PARITY_EVEN:
      t.c_cflag |= PARENB;
      break;

    case LINE_PARITY_ODD:
      t.c_cflag |= PARENB | PARODD;
      break;

#if defined(CMSPAR)
    case LINE_PARITY_MARK:
      t.c_cflag |= PARENB | PARODD | CMSPAR;
      break;

    case LINE_PARITY_SPACE:
      t.c_cflag |= PARENB | CMSPAR;
      break;
#endif

    default:
      break;
    }

  if (l->stop2)
    t.c_cflag |= CSTOPB;

  cfsetispeed(&t, nearest_speed(l->rx_rate)->code);
  cfsetospeed(&t, nearest_speed(l->tx_rate)->code);
  tcsetattr(l->in_fd, TCSANOW, &t);
  l->applied = 1;
  l->settle = 0;
}


/* Reports a serial device's format when it has settled on a new one */
static void
show_format(int port)
{
  struct line *l;
  int rate, parity, stop;


  l = &lines[port];

  if (l->settle < SETTLE_POLLS)
    {
      l->settle++;
      return;
    }

  if (!l->applied || (l->shown_rate == l->tx_rate && l->shown_bits == l->bits
		      && l->shown_parity == l->parity
		      && l->shown_stop2 == l->stop2))
    return;

  l->shown_rate = l->tx_rate;
  l->shown_bits = l->bits;
  l->shown_parity = l->parity;
  l->shown_stop2 = l->stop2;
  parity = "NEOMS"[l->parity];
  stop = l->stop2 ? 2 : 1;
  rate = nearest_speed(l->tx_rate)->rate;

  if (rate == l->tx_rate)
    sim_message("port %d: %s at %d %d%c%d", port + 1, l->device, rate,
		l->bits, parity, stop);
  else
    sim_message("port %d: %s at %d %d%c%d (the port is at %d)", port + 1,
		l->device, rate, l->bits, parity, stop, l->tx_rate);

#if !defined(CMSPAR)

  if (l->parity == LINE_PARITY_MARK || l->parity == LINE_PARITY_SPACE)
    sim_message("port %d: this host has no mark or space parity; %s has "
		"none", port + 1, l->device);

#endif
}


/* Sets a serial device's DTR and RTS as the board has them */
static void
apply_modem(struct line *l)
{
  int bits;


  if (l->kind != LINE_SERIAL || l->in_fd < 0)
    return;

  bits = TIOCM_DTR;
  ioctl(l->in_fd, l->dtr ? TIOCMBIS : TIOCMBIC, &bits);
  bits = TIOCM_RTS;
  ioctl(l->in_fd, l->rts ? TIOCMBIS : TIOCMBIC, &bits);
}


/* Samples a serial device's modem inputs; a change goes to the board */
static void
poll_modem(int port)
{
  struct line *l;
  int bits, signals;


  l = &lines[port];

  if (l->kind != LINE_SERIAL || l->in_fd < 0 || !l->modem_ok || l->local)
    return;

  if (ioctl(l->in_fd, TIOCMGET, &bits) < 0)
    return;

  signals = 0;

  if (bits & TIOCM_CTS)
    signals |= 1 << LINE_SIG_CTS;

  if (bits & TIOCM_DSR)
    signals |= 1 << LINE_SIG_DSR;

  if (bits & TIOCM_CAR)
    signals |= 1 << LINE_SIG_DCD;

  if (bits & TIOCM_RNG)
    signals |= 1 << LINE_SIG_RI;

  if (signals != l->signals)
    {
      l->signals = signals;
      inputs_changed(port);
    }
}


/* A serial device has gone away (an adapter unplugged, for example) */
static void
serial_lost(int port)
{
  struct line *l;


  l = &lines[port];
  sim_message("port %d: %s: %s; the port is disconnected", port + 1,
	      l->device, errno != 0 ? strerror(errno) : "end of file");
  close(l->in_fd);
  l->in_fd = -1;
  l->out_fd = -1;
  l->tx_count = 0;
  l->signals = 0;
  set_connected(port, 0);
}


int
line_open(int port, const struct sim_line_spec *spec)
{
  struct line *l;


  l = &lines[port];
  l->kind = spec->kind;
  l->in_fd = -1;
  l->out_fd = -1;
  l->listen_fd = -1;

  switch (spec->kind)
    {
    case LINE_STDIO:
      return(open_stdio(l));

    case LINE_TCP:
      return(open_tcp(l, port, spec->tcp_port));

    case LINE_PTY:
      return(open_pty(l, port));

    case LINE_SERIAL:
      return(open_serial(l, port, spec));

    default:
      return(0);
    }
}


/* Tells the board that a port's inputs may have changed */
static void
inputs_changed(int port)
{
  duart_inputs_changed(port / 2);
  gatearray_inputs_changed();
}


/* Something was connected to or disconnected from a port */
static void
set_connected(int port, int connected)
{
  lines[port].connected = connected;
  inputs_changed(port);
}


/* Writes what the port has transmitted */
static void
flush_tx(int port)
{
  struct line *l;
  ssize_t done;


  l = &lines[port];

  if (l->tx_count == 0)
    return;

  if (l->out_fd < 0)
    {
      l->tx_count = 0;
      return;
    }

  done = write(l->out_fd, l->tx, (size_t)l->tx_count);

  if (done < 0)
    {
      if (errno == EAGAIN || errno == EINTR)
	return;

      if (l->kind == LINE_TCP)
	{
	  close(l->in_fd);
	  l->in_fd = -1;
	  l->out_fd = -1;
	  set_connected(port, 0);
	  sim_message("port %d: client disconnected", port + 1);
	}
      else if (l->kind == LINE_SERIAL)
	{
	  serial_lost(port);
	  return;
	}

      l->tx_count = 0;

      return;
    }

  memmove(l->tx, l->tx + done, (size_t)(l->tx_count - done));
  l->tx_count -= (int)done;
}


/*
** Takes a byte read from a serial device: the line discipline marks a
** break as 0xff 0x00 0x00, a character received with an error as 0xff
** 0x00 and the character, and a received 0xff as 0xff 0xff.
*/
static void
rx_put(struct line *l, int c)
{
  int value;


  value = -1;

  switch (l->mark)
    {
    case 1:
      if (c == 0xff)
	value = 0xff;
      else if (c == 0)
	l->mark = 2;
      else
	value = c;

      if (l->mark == 1)
	l->mark = 0;
      break;

    case 2:
      value = c == 0 ? LINE_RX_BREAK : LINE_RX_ERROR | c;
      l->mark = 0;
      break;

    default:
      if (c == 0xff)
	l->mark = 1;
      else
	value = c;
      break;
    }

  if (value < 0)
    return;

  l->rx[(l->rx_head + l->rx_count) % BUFFER_SIZE] = (unsigned short)value;
  l->rx_count++;
}


/* Reads what is waiting for a port, as far as there is room */
static void
read_input(int port)
{
  unsigned char buffer[BUFFER_SIZE];
  struct line *l;
  ssize_t got;
  int room, i, c;


  l = &lines[port];
  room = BUFFER_SIZE - l->rx_count;

  if (room <= 0)
    return;

  got = read(l->in_fd, buffer, (size_t)room);

  if (got < 0 && (errno == EAGAIN || errno == EINTR))
    return;

  if (got < 0 && errno == EIO && l->kind != LINE_SERIAL)
    return;

  if (got <= 0)
    {
      if (got == 0)
	errno = 0;

      if (l->kind == LINE_TCP)
	{
	  close(l->in_fd);
	  l->out_fd = -1;
	  set_connected(port, 0);
	  sim_message("port %d: client disconnected", port + 1);
	}
      else if (l->kind == LINE_SERIAL)
	{
	  serial_lost(port);
	  return;
	}

      l->in_fd = -1;

      return;
    }

  for (i = 0; i < got; i++)
    {
      c = buffer[i];

      if (l->kind == LINE_SERIAL)
	{
	  rx_put(l, c);
	  continue;
	}

      if (l->kind == LINE_STDIO)
	{
	  if (l->escape)
	    {
	      l->escape = 0;

	      if (c == 'q' || c == 'Q')
		{
		  sim_quit(EXIT_SIM_OK);
		  return;
		}

	      if (c != ESCAPE_CHAR)
		continue;
	    }
	  else if (c == ESCAPE_CHAR)
	    {
	      l->escape = 1;
	      continue;
	    }
	}

      l->rx[(l->rx_head + l->rx_count) % BUFFER_SIZE] = (unsigned short)c;
      l->rx_count++;
    }
}


/* Moves data to and from the host for every port, without blocking */
void
line_poll(void)
{
  struct pollfd fds[16];
  nfds_t count;
  int which[16], kinds[16];
  int port, n, i, fd;


  n = 0;

  for (port = 0; port < 8; port++)
    {
      if (lines[port].kind == LINE_SERIAL)
	{
	  apply_format(&lines[port]);
	  show_format(port);
	  poll_modem(port);
	}

      flush_tx(port);

      if (lines[port].listen_fd >= 0)
	{
	  fds[n].fd = lines[port].listen_fd;
	  fds[n].events = POLLIN;
	  which[n] = port;
	  kinds[n++] = 1;
	}

      if (lines[port].in_fd >= 0 && lines[port].rx_count < BUFFER_SIZE)
	{
	  fds[n].fd = lines[port].in_fd;
	  fds[n].events = POLLIN;
	  which[n] = port;
	  kinds[n++] = 0;
	}
    }

  count = (unsigned int)n;

  if (n == 0 || poll(fds, count, 0) <= 0)
    return;

  for (i = 0; i < n; i++)
    {
      if (!(fds[i].revents & (POLLIN | POLLHUP | POLLERR)))
	continue;

      port = which[i];

      if (kinds[i])
	{
	  fd = accept(lines[port].listen_fd, NULL, NULL);

	  if (fd < 0)
	    continue;

	  if (lines[port].in_fd >= 0)
	    {
	      close(fd);
	      continue;
	    }

	  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	  lines[port].in_fd = fd;
	  lines[port].out_fd = fd;
	  lines[port].rx_count = 0;
	  set_connected(port, 1);
	  sim_message("port %d: client connected", port + 1);
	}
      else if (lines[port].in_fd >= 0)
	read_input(port);
    }
}


int
line_rx_ready(int port)
{
  return(lines[port].rx_count > 0);
}


/*
** The next character received, LINE_RX_BREAK, or a character with
** LINE_RX_ERROR added; -1 for none
*/
int
line_rx_get(int port)
{
  struct line *l;
  int c;


  l = &lines[port];

  if (l->rx_count == 0)
    return(-1);

  c = l->rx[l->rx_head];
  l->rx_head = (l->rx_head + 1) % BUFFER_SIZE;
  l->rx_count--;

  return(c);
}


/* A character transmitted by a port */
void
line_tx_put(int port, int c)
{
  struct line *l;


  l = &lines[port];

  if (l->out_fd < 0)
    return;

  if (l->kind == LINE_SERIAL)
    apply_format(l);

  if (l->tx_count == BUFFER_SIZE)
    flush_tx(port);

  if (l->tx_count < BUFFER_SIZE)
    l->tx[l->tx_count++] = (unsigned char)c;

  if (l->kind == LINE_SERIAL)
    flush_tx(port);
}


/* Whether a port's transmitter must wait: a serial device is behind */
int
line_tx_busy(int port)
{
  return(lines[port].kind == LINE_SERIAL && lines[port].tx_count >= TX_HOLD);
}


/* A modem input of a port: 1 asserted */
int
line_signal(int port, int sig)
{
  struct line *l;


  l = &lines[port];

  if (l->kind == LINE_SERIAL)
    {
      if (l->in_fd < 0)
	return(0);

      if (l->local || !l->modem_ok)
	return(sig != LINE_SIG_RI);
      return((l->signals >> sig) & 1);
    }

  if (sig == LINE_SIG_RI)
    return(0);

  if (sig != LINE_SIG_CTS && !sim_cfg.modem_signals)
    return(0);

  return(l->connected);
}


int
line_loopback(int port)
{
  return(lines[port].kind == LINE_LOOPBACK);
}


/*
** The character format of a port's DUART channel: its receive and
** transmit rates, data bits, parity (LINE_PARITY_...) and whether it has
** two stop bits.  A serial device follows it before the next character
** it sends, or at the next poll.
*/
void
line_format(int port, int rx_rate, int tx_rate, int bits, int parity,
	    int stop2)
{
  struct line *l;


  l = &lines[port];

  if (l->rx_rate == rx_rate && l->tx_rate == tx_rate && l->bits == bits
      && l->parity == parity && l->stop2 == stop2)
    return;

  l->rx_rate = rx_rate;
  l->tx_rate = tx_rate;
  l->bits = bits;
  l->parity = parity;
  l->stop2 = stop2;
  l->format_dirty = 1;
}


/* A port starts (on = 1) or ends sending a break */
void
line_break(int port, int on)
{
  struct line *l;


  l = &lines[port];

  if (l->kind != LINE_SERIAL || l->in_fd < 0 || l->breaking == on)
    return;

  flush_tx(port);
  l->breaking = on;
  ioctl(l->in_fd, on ? TIOCSBRK : TIOCCBRK);
}


/* The board's RTS for a port: 1 asserted */
void
line_set_rts(int port, int on)
{
  if (lines[port].rts == on)
    return;

  lines[port].rts = on;
  apply_modem(&lines[port]);
}


/* The board's DTR for a port: 1 asserted */
void
line_set_dtr(int port, int on)
{
  if (lines[port].dtr == on)
    return;

  lines[port].dtr = on;
  apply_modem(&lines[port]);
}


void
line_close_all(void)
{
  struct line *l;
  int port;


  for (port = 0; port < 8; port++)
    {
      l = &lines[port];
      flush_tx(port);

      if (l->kind == LINE_SERIAL && l->in_fd >= 0)
	{
	  if (l->breaking)
	    ioctl(l->in_fd, TIOCCBRK);

	  if (l->saved_ok)
	    tcsetattr(l->in_fd, TCSANOW, &l->saved);

#if defined(TIOCNXCL)
	  ioctl(l->in_fd, TIOCNXCL);
#endif
	}

      if (l->kind != LINE_STDIO && l->in_fd >= 0)
	close(l->in_fd);

      if (l->listen_fd >= 0)
	close(l->listen_fd);

      l->in_fd = -1;
      l->out_fd = -1;
      l->listen_fd = -1;
    }

  restore_terminal();
}
