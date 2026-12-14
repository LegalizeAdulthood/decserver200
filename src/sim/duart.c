/*
**
**  duart.c - ds200sim: the four 2681 (MC68681) DUARTs
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** Each DUART has two serial channels, a counter/timer, a 7-bit input
** port with change detection on IP0-IP3, and an 8-bit output port whose
** pins can carry the timer and the receive and transmit ready signals.
** A channel has the mode registers, the clock select, the command
** register, a three-deep receive FIFO behind a receive shift register,
** and a transmit holding register in front of a transmit shift register.
** Characters take their real time on the line, from the baud rate and
** the format.  A character is carried as the bits that follow its start
** bit, so that a receiver set up differently from the transmitter sees
** the parity and framing errors a real one would.  Local loopback (MR2
** bits 7-6 = 10) feeds the transmitter into the receiver; auto echo and
** remote loopback are also handled.
**
** On a looped line (local loopback, or a loopback connector on the port
** in normal mode) the line itself is simulated: the transmitted characters
** and breaks are kept as levels in time, and the receiver finds each start
** bit and samples the bits in their middles at its own speed, as a real
** one does.  So a receiver at another speed than the transmitter sees the
** framing errors self test 32 expects, and a break is received as a zero
** character with the break bit, with a break change at its start and end.
**
** The counter/timer in timer mode is a square wave that changes state
** every "preset" clocks; the interrupt status bit 3 is set as the output
** goes low, once per cycle.  The START command reloads the counter and
** forces the output high (inactive), so that a handler that restarts its
** timer at every interrupt gets one interrupt per preset count, which
** gives the firmware's 100 Hz tick from 1.8432 MHz / 0x47e0.  That the
** output starts high and that the interrupt comes as it goes low is
** inferred from the firmware, not taken from the data sheet.  The STOP
** command clears status bit 3 (and stops the counter in counter mode).
**
** Output pins are the complement of the output port register bits, or
** the functions selected by the OPCR; asserted means low.  Every change
** of the pins is passed to the board (board.c), which wires them up.
** The DUARTs are held reset while config latch bit 7 is clear.
**
*/

#include <string.h>

#include "sim.h"

#define CH_MODE_NORMAL  0
#define CH_MODE_ECHO    1
#define CH_MODE_LOCAL   2
#define CH_MODE_REMOTE  3

#define SR_RXRDY        0x01
#define SR_FFULL        0x02
#define SR_TXRDY        0x04
#define SR_TXEMT        0x08
#define SR_OVERRUN      0x10
#define SR_PARITY       0x20
#define SR_FRAMING      0x40
#define SR_BREAK        0x80

#define ISR_DELTA_BREAK_A       0x04
#define ISR_COUNTER     0x08
#define ISR_DELTA_BREAK_B       0x40
#define ISR_INPUT       0x80

#define WIRE_CHARS      16
#define NEVER           UINT64_MAX

/* A character on a looped line: its start, bits and bit time (1/16 cycles) */
struct wire_char
{
  uint64_t start;
  uint32_t frame, bit16;
  unsigned int nbits;
};

struct channel
{
  unsigned char mr1, mr2, csr, mr_ptr, rx_on, tx_on;
  unsigned char fifo[3], fifo_st[3], hold, hold_st, hold_valid, fifo_n;
  unsigned char overrun, block_err, thr, thr_full, tsr, tsr_busy;
  unsigned char breaking, break_pending, rx_in_break, last_rx;
  uint32_t tsr_bits;
  uint64_t tsr_done, rx_free_at, rx_scan, brk_start, brk_end;
  struct wire_char wire[WIRE_CHARS];
  int wire_n;
};

struct duart
{
  struct channel ch[2];
  unsigned char isr_latch, imr, acr, ivr, opr, opcr, ipcr, ip_last;
  unsigned char in_reset, counting, ct_out, ct_ready;
  unsigned int preset, count, prescale;
  unsigned int pins;
  uint64_t last;
};

void duart_init(void);
void duart_reset(int);
void duart_hold_reset(int);
static void channel_reset(struct channel *);
static unsigned int timer_preset(struct duart *);
static int channel_rate(struct duart *, struct channel *, int);
static uint64_t char_time(struct duart *, struct channel *, int);
static int data_bits(struct channel *);
static void report_format(int, int);
static uint32_t make_frame(struct channel *, unsigned int);
static void rx_frame(struct duart *, int, uint32_t);
static void rx_push(struct channel *, unsigned int, unsigned int);
static void rx_pop(struct channel *);
static unsigned int status(struct channel *);
static unsigned int interrupt_status(struct duart *);
static void update(int);
static void timer_start(struct duart *);
static void timer_clock(int, unsigned long);
static void command(int, int, unsigned int);
static uint32_t bit_time16(struct duart *, struct channel *, int);
static int uses_wire(int, int);
static int tx_held(int, int);
static void wire_add(struct channel *, uint64_t, uint32_t, unsigned int,
		     uint32_t);
static int wire_level(struct channel *, uint64_t);
static uint64_t wire_edge(struct channel *, uint64_t, uint64_t, int);
static void wire_receive(int, int, uint64_t);
static void transmit_load(struct duart *, int, uint64_t);
static void transmit_done(int, int);
static void channel_advance(int, int, uint64_t);
unsigned int duart_read(int, int);
void duart_write(int, int, unsigned int);
void duart_advance(uint64_t);
void duart_ip2_edge(int);
void duart_inputs_changed(int);
unsigned int duart_output_pins(int);

static struct duart duarts[4];
static int intr_mask;

/* The two sets of baud rates of the baud rate generator (ACR bit 7) */
static const int rates[2][13] = {
  {50, 110, 134, 200, 300, 600, 1200, 1050, 2400, 4800, 7200, 9600, 38400},
  {75, 110, 134, 150, 300, 600, 1200, 2000, 2400, 4800, 1800, 9600, 19200}
};


void
duart_init(void)
{
  int n;


  memset(duarts, 0, sizeof(duarts));
  intr_mask = 0;

  for (n = 0; n < 4; n++)
    {
      duarts[n].ch[0].mr2 = 0x07;
      duarts[n].ch[1].mr2 = 0x07;
      duarts[n].ch[0].mr1 = 0x13;
      duarts[n].ch[1].mr1 = 0x13;
      duarts[n].ch[0].csr = 0xbb;
      duarts[n].ch[1].csr = 0xbb;
      duarts[n].preset = 0xffff;
      duarts[n].pins = 0xff;
      duart_reset(n);
      report_format(n, 0);
      report_format(n, 1);
    }
}


/*
** The reset input: the registers the data sheet names are cleared, the
** output pins go high, the MR pointers point at MR1 and the receivers
** and transmitters are disabled.  MR1, MR2, CSR, ACR and the presets
** keep their values.
*/
void
duart_reset(int n)
{
  struct duart *d;


  d = &duarts[n];
  channel_reset(&d->ch[0]);
  channel_reset(&d->ch[1]);
  d->isr_latch = 0;
  d->imr = 0;
  d->ipcr = 0;
  d->ivr = 0x0f;
  d->opr = 0;
  d->opcr = 0;
  d->counting = 0;
  d->ct_out = 1;
  d->ct_ready = 0;
  d->count = timer_preset(d);
  d->ip_last = (unsigned char)(board_duart_inputs(n) & 0x0f);
  line_break(2 * n, 0);
  line_break(2 * n + 1, 0);
  update(n);
}


/* Config latch bit 7: hold the DUART in reset (1) or let it run (0) */
void
duart_hold_reset(int hold)
{
  int n;


  for (n = 0; n < 4; n++)
    {
      if (hold && !duarts[n].in_reset)
	{
	  duarts[n].in_reset = 1;
	  duart_reset(n);
	}
      else if (!hold)
	duarts[n].in_reset = 0;
    }
}


static void
channel_reset(struct channel *c)
{
  c->mr_ptr = 0;
  c->rx_on = 0;
  c->tx_on = 0;
  c->fifo_n = 0;
  c->hold_valid = 0;
  c->overrun = 0;
  c->block_err = 0;
  c->thr_full = 0;
  c->tsr_busy = 0;
  c->breaking = 0;
  c->break_pending = 0;
  c->rx_in_break = 0;
  c->brk_start = NEVER;
  c->brk_end = NEVER;
  c->wire_n = 0;
}


static unsigned int
timer_preset(struct duart *d)
{
  if (d->preset == 0)
    return(0x10000);
  return(d->preset);
}


/* The baud rate of a channel's receiver (rx = 1) or transmitter */
static int
channel_rate(struct duart *d, struct channel *c, int rx)
{
  unsigned int code, clock;


  code = rx ? (unsigned int)(c->csr >> 4) : (unsigned int)(c->csr & 15);

  if (code < 13)
    return(rates[(d->acr >> 7) & 1][code]);

  if (code == 13)
    {
      clock = ((d->acr >> 4) & 7) == 6 ? SIM_X1_HZ : SIM_TIMER_CLK_HZ;

      if (d->acr & 0x10)
	clock /= 16;
      return((int)(clock / (2 * timer_preset(d) * 16)) + 1);
    }

  return(9600);
}


/* The time a character takes on the line, in CPU cycles */
static uint64_t
char_time(struct duart *d, struct channel *c, int rx)
{
  unsigned int sixteenths, stop;
  uint64_t total;
  int rate;


  rate = channel_rate(d, c, rx);
  stop = c->mr2 & 15;

  if (data_bits(c) == 5)
    stop = stop < 8 ? 17 + stop : 25 + stop - 8;
  else
    stop = stop < 8 ? 9 + stop : 25 + stop - 8;

  sixteenths = 16 * (1 + (unsigned int)data_bits(c)) + stop;

  if ((c->mr1 & 0x18) != 0x10)
    sixteenths += 16;

  total = sixteenths;
  total *= SIM_CPU_HZ;

  return(total / (16u * (unsigned int)rate));
}


static int
data_bits(struct channel *c)
{
  return(5 + (c->mr1 & 3));
}


/* Tells the line a channel's rates and character format */
static void
report_format(int n, int chn)
{
  struct duart *d;
  struct channel *c;
  int parity;


  d = &duarts[n];
  c = &d->ch[chn];

  switch ((c->mr1 >> 3) & 3)
    {
    case 0:
      parity = (c->mr1 & 4) ? LINE_PARITY_ODD : LINE_PARITY_EVEN;
      break;

    case 1:
      parity = (c->mr1 & 4) ? LINE_PARITY_MARK : LINE_PARITY_SPACE;
      break;

    default:
      parity = LINE_PARITY_NONE;
      break;
    }

  line_format(2 * n + chn, channel_rate(d, c, 1), channel_rate(d, c, 0),
	      data_bits(c), parity, (c->mr2 & 15) >= 8);
}


/*
** The line levels of a character after its start bit, bit 0 first: the
** data bits, the parity bit if any, then mark (1) for the stop bits and
** beyond.
*/
static uint32_t
make_frame(struct channel *c, unsigned int value)
{
  uint32_t frame, parity;
  int bits, i;


  bits = data_bits(c);
  value &= (1u << bits) - 1;
  frame = 0xffffffffu << bits | value;

  switch ((c->mr1 >> 3) & 3)
    {
    case 0:
      parity = (c->mr1 >> 2) & 1;

      for (i = 0; i < bits; i++)
	parity ^= (value >> i) & 1;

      frame &= ~(1u << bits);
      frame |= parity << bits;
      break;

    case 1:
    case 3:
      frame &= ~(1u << bits);
      frame |= (uint32_t)((c->mr1 >> 2) & 1) << bits;
      break;

    default:
      break;
    }

  return(frame);
}


/* A character arrives at a receiver: decode it with the receiver's format */
static void
rx_frame(struct duart *d, int chn, uint32_t frame)
{
  struct channel *c;
  unsigned int value, st, parity, expected;
  int bits, pos, i;


  c = &d->ch[chn];

  if (!c->rx_on)
    return;

  bits = data_bits(c);
  value = frame & ((1u << bits) - 1);
  pos = bits;
  st = 0;

  switch ((c->mr1 >> 3) & 3)
    {
    case 0:
      parity = (frame >> pos) & 1;
      expected = (c->mr1 >> 2) & 1;

      for (i = 0; i < bits; i++)
	expected ^= (value >> i) & 1;

      if (parity != expected)
	st |= SR_PARITY;

      pos++;
      break;

    case 1:
      if (((frame >> pos) & 1) != (unsigned int)((c->mr1 >> 2) & 1))
	st |= SR_PARITY;

      pos++;
      break;

    case 3:
      if ((frame >> pos) & 1)
	st |= SR_PARITY;

      pos++;
      break;

    default:
      break;
    }

  if (!((frame >> pos) & 1))
    st |= SR_FRAMING;

  rx_push(c, value, st);
}


/* Puts a received character into the FIFO, the shift register, or overruns */
static void
rx_push(struct channel *c, unsigned int value, unsigned int st)
{
  c->block_err |= (unsigned char)st;

  if (c->fifo_n < 3)
    {
      c->fifo[c->fifo_n] = (unsigned char)value;
      c->fifo_st[c->fifo_n] = (unsigned char)st;
      c->fifo_n++;
      return;
    }

  if (c->hold_valid)
    c->overrun = 1;

  c->hold = (unsigned char)value;
  c->hold_st = (unsigned char)st;
  c->hold_valid = 1;
}


/* Reading the receive holding register */
static void
rx_pop(struct channel *c)
{
  if (c->fifo_n == 0)
    return;

  c->last_rx = c->fifo[0];
  c->fifo[0] = c->fifo[1];
  c->fifo_st[0] = c->fifo_st[1];
  c->fifo[1] = c->fifo[2];
  c->fifo_st[1] = c->fifo_st[2];
  c->fifo_n--;

  if (c->hold_valid)
    {
      c->fifo[c->fifo_n] = c->hold;
      c->fifo_st[c->fifo_n] = c->hold_st;
      c->fifo_n++;
      c->hold_valid = 0;
    }
}


/* The status register of a channel */
static unsigned int
status(struct channel *c)
{
  unsigned int sr;


  sr = 0;

  if (c->fifo_n > 0)
    sr |= SR_RXRDY;

  if (c->fifo_n == 3)
    sr |= SR_FFULL;

  if (c->tx_on && !c->thr_full)
    {
      sr |= SR_TXRDY;

      if (!c->tsr_busy)
	sr |= SR_TXEMT;
    }

  if (c->overrun)
    sr |= SR_OVERRUN;

  if (c->mr1 & 0x20)
    sr |= c->block_err & (SR_PARITY | SR_FRAMING | SR_BREAK);
  else if (c->fifo_n > 0)
    sr |= c->fifo_st[0];

  return(sr);
}


/* The interrupt status register */
static unsigned int
interrupt_status(struct duart *d)
{
  unsigned int isr, sr;
  int chn;


  isr = d->isr_latch;

  for (chn = 0; chn < 2; chn++)
    {
      sr = status(&d->ch[chn]);

      if (sr & SR_TXRDY)
	isr |= 0x01u << (4 * chn);

      if (d->ch[chn].mr1 & 0x40)
	{
	  if (sr & SR_FFULL)
	    isr |= 0x02u << (4 * chn);
	}
      else if (sr & SR_RXRDY)
	isr |= 0x02u << (4 * chn);
    }

  if (d->ipcr & 0xf0 & (unsigned int)(d->acr << 4))
    isr |= ISR_INPUT;

  return(isr);
}


/* Recomputes the output pins and the interrupt output, and tells the board */
static void
update(int n)
{
  struct duart *d;
  unsigned int pins, old, isr;
  int intr;


  d = &duarts[n];
  pins = ~(unsigned int)d->opr & 0xff;
  isr = interrupt_status(d);

  if (d->opcr & 0x03)
    pins |= 0x04;

  switch ((d->opcr >> 2) & 3)
    {
    case 1:
      pins &= ~0x08u;

      if ((d->acr & 0x40) ? d->ct_out : !d->ct_ready)
	pins |= 0x08;
      break;

    case 2:
    case 3:
      pins |= 0x08;
      break;

    default:
      break;
    }

  if (d->opcr & 0x10)
    pins = (isr & 0x02) ? pins & ~0x10u : pins | 0x10;

  if (d->opcr & 0x20)
    pins = (isr & 0x20) ? pins & ~0x20u : pins | 0x20;

  if (d->opcr & 0x40)
    pins = (isr & 0x01) ? pins & ~0x40u : pins | 0x40;

  if (d->opcr & 0x80)
    pins = (isr & 0x10) ? pins & ~0x80u : pins | 0x80;

  if (d->in_reset)
    pins = 0xff;

  old = d->pins;
  d->pins = pins;
  intr = !d->in_reset && (isr & d->imr) != 0;

  if (intr != ((intr_mask >> n) & 1))
    {
      intr_mask ^= 1 << n;
      irq_set(IRQ_LEVEL_MODEM, IRQ_SRC_CTS, intr_mask != 0);
    }

  if (pins != old)
    board_duart_outputs(n, old, pins);
}


/* The START command: reload the counter; in timer mode the output goes high */
static void
timer_start(struct duart *d)
{
  d->count = timer_preset(d);
  d->prescale = 0;

  if (d->acr & 0x40)
    d->ct_out = 1;
  else
    d->counting = 1;
}


/* Clocks the counter/timer the given number of times */
static void
timer_clock(int n, unsigned long ticks)
{
  struct duart *d;


  d = &duarts[n];

  if (d->in_reset)
    return;

  if (!(d->acr & 0x40))
    {
      if (!d->counting)
	return;

      while (ticks > 0)
	{
	  if (ticks < d->count)
	    {
	      d->count -= (unsigned int)ticks;
	      break;
	    }

	  ticks -= d->count;
	  d->count = 0x10000;
	  d->isr_latch |= ISR_COUNTER;
	  d->ct_ready = 1;
	  update(n);
	}

      return;
    }

  while (ticks > 0 && !d->in_reset)
    {
      if (ticks < d->count)
	{
	  d->count -= (unsigned int)ticks;
	  break;
	}

      ticks -= d->count;
      d->count = timer_preset(d);
      d->ct_out = !d->ct_out;

      if (!d->ct_out)
	d->isr_latch |= ISR_COUNTER;

      update(n);
    }
}


/* The command register of a channel */
static void
command(int n, int chn, unsigned int value)
{
  struct duart *d;
  struct channel *c;


  d = &duarts[n];
  c = &d->ch[chn];

  switch ((value >> 4) & 7)
    {
    case 1:
      c->mr_ptr = 0;
      break;

    case 2:
      c->rx_on = 0;
      c->fifo_n = 0;
      c->hold_valid = 0;
      break;

    case 3:
      c->tx_on = 0;
      c->thr_full = 0;
      c->tsr_busy = 0;
      c->break_pending = 0;

      if (c->breaking)
	{
	  c->breaking = 0;
	  c->brk_end = cpu_now();
	  line_break(2 * n + chn, 0);
	}
      break;

    case 4:
      c->overrun = 0;
      c->block_err = 0;
      c->fifo_st[0] = 0;
      c->fifo_st[1] = 0;
      c->fifo_st[2] = 0;
      c->hold_st = 0;
      break;

    case 5:
      d->isr_latch &= (unsigned char)~(chn ? ISR_DELTA_BREAK_B
				       : ISR_DELTA_BREAK_A);
      break;

    case 6:
      c->break_pending = 1;
      break;

    case 7:
      c->break_pending = 0;

      if (c->breaking)
	{
	  c->breaking = 0;
	  c->brk_end = cpu_now();
	  line_break(2 * n + chn, 0);
	}
      break;

    default:
      break;
    }

  if ((value & 0x0c) == 0x04)
    c->tx_on = 1;
  else if ((value & 0x0c) == 0x08)
    c->tx_on = 0;

  if ((value & 0x03) == 0x01)
    {
      if (!c->rx_on)
	{
	  c->rx_free_at = cpu_now();
	  c->rx_scan = cpu_now();
	  c->rx_in_break = 0;
	}

      c->rx_on = 1;
    }
  else if ((value & 0x03) == 0x02)
    c->rx_on = 0;
}


/* The bit time at a channel's receive (rx = 1) or transmit rate, x16 */
static uint32_t
bit_time16(struct duart *d, struct channel *c, int rx)
{
  return(16u * SIM_CPU_HZ / (unsigned int)channel_rate(d, c, rx));
}


/* Whether a channel's line is looped: local loopback or a connector */
static int
uses_wire(int n, int chn)
{
  int mode;


  mode = duarts[n].ch[chn].mr2 >> 6;

  if (mode == CH_MODE_LOCAL)
    return(1);
  return(mode == CH_MODE_NORMAL && line_loopback(2 * n + chn));
}


/* Whether a channel must wait to send: the host's line is behind */
static int
tx_held(int n, int chn)
{
  if ((duarts[n].ch[chn].mr2 >> 6) != CH_MODE_NORMAL || uses_wire(n, chn))
    return(0);
  return(line_tx_busy(2 * n + chn));
}


/* Puts a character on a looped line */
static void
wire_add(struct channel *c, uint64_t start, uint32_t frame,
	 unsigned int nbits, uint32_t bit16)
{
  if (c->wire_n == WIRE_CHARS)
    {
      memmove(&c->wire[0], &c->wire[1],
	      sizeof(c->wire[0]) * (WIRE_CHARS - 1));
      c->wire_n--;
    }

  c->wire[c->wire_n].start = start;
  c->wire[c->wire_n].frame = frame;
  c->wire[c->wire_n].nbits = nbits;
  c->wire[c->wire_n].bit16 = bit16;
  c->wire_n++;
}


/*
** The level of a looped line at time t: 1 mark, 0 space.  A character
** started later overrides the end of the stop bits of the one before.
*/
static int
wire_level(struct channel *c, uint64_t t)
{
  struct wire_char *w;
  uint64_t j;
  int i;


  if (t >= c->brk_start && t < c->brk_end)
    return(0);

  for (i = c->wire_n - 1; i >= 0; i--)
    {
      w = &c->wire[i];

      if (t < w->start)
	continue;

      j = (t - w->start) * 16 / w->bit16;

      if (j >= w->nbits)
	continue;

      if (j == 0)
	return(0);

      return((int)(w->frame >> (j - 1)) & 1);
    }

  return(1);
}


/*
** The first falling (rising = 0) or rising edge of a looped line at or
** after from and not after now, or NEVER.
*/
static uint64_t
wire_edge(struct channel *c, uint64_t from, uint64_t now, int rising)
{
  struct wire_char *w;
  uint64_t best, t, offset;
  unsigned int j, last;
  int i, before, after;


  best = NEVER;

  for (i = 0; i <= c->wire_n; i++)
    {
      last = i < c->wire_n ? c->wire[i].nbits : 1;

      for (j = 0; j <= last; j++)
	{
	  if (i < c->wire_n)
	    {
	      w = &c->wire[i];
	      offset = j;
	      t = w->start + (offset * w->bit16 + 15) / 16;
	    }
	  else
	    t = j ? c->brk_end : c->brk_start;

	  if (t < from || t > now || t >= best || t == 0)
	    continue;

	  before = wire_level(c, t - 1);
	  after = wire_level(c, t);

	  if (rising ? (!before && after) : (before && !after))
	    best = t;
	}
    }

  return(best);
}


/* The receiver of a looped line: start bits, samples, breaks */
static void
wire_receive(int n, int chn, uint64_t now)
{
  struct duart *d;
  struct channel *c;
  uint64_t t0, t_last, span;
  uint32_t frame, bit16;
  int nsamp, k, level, zero;


  d = &duarts[n];
  c = &d->ch[chn];

  while (1)
    {
      if (!c->rx_on)
	{
	  c->rx_scan = now;
	  c->rx_in_break = 0;
	  return;
	}

      if (c->rx_in_break)
	{
	  t0 = wire_edge(c, c->rx_scan, now, 1);

	  if (t0 == NEVER)
	    return;

	  c->rx_in_break = 0;
	  c->rx_scan = t0;
	  d->isr_latch |= chn ? ISR_DELTA_BREAK_B : ISR_DELTA_BREAK_A;
	  continue;
	}

      t0 = wire_edge(c, c->rx_scan, now, 0);

      if (t0 == NEVER)
	return;

      bit16 = bit_time16(d, c, 1);
      nsamp = data_bits(c) + ((c->mr1 & 0x18) == 0x10 ? 0 : 1) + 1;
      span = (unsigned int)nsamp;
      t_last = t0 + (span * bit16 + bit16 / 2) / 16;

      if (t_last > now)
	return;

      if (wire_level(c, t0 + bit16 / 32))
	{
	  c->rx_scan = t0 + 1;
	  continue;
	}

      frame = 0;
      zero = 1;

      for (k = 0; k < nsamp; k++)
	{
	  span = (unsigned int)k + 1;
	  level = wire_level(c, t0 + (span * bit16 + bit16 / 2) / 16);
	  frame |= (uint32_t)level << k;

	  if (level)
	    zero = 0;
	}

      c->rx_scan = t_last;

      if (zero)
	{
	  rx_push(c, 0, SR_BREAK);
	  c->rx_in_break = 1;
	  d->isr_latch |= chn ? ISR_DELTA_BREAK_B : ISR_DELTA_BREAK_A;
	  continue;
	}

      rx_frame(d, chn, frame | 0xffffffffu << nsamp);
    }
}


/* Moves the holding register into the shift register at the given time */
static void
transmit_load(struct duart *d, int chn, uint64_t when)
{
  struct channel *c;
  unsigned int nbits;


  c = &d->ch[chn];
  c->tsr = c->thr;
  c->tsr_bits = make_frame(c, c->thr);
  c->thr_full = 0;
  c->tsr_busy = 1;
  c->tsr_done = when + char_time(d, c, 0);

  if (uses_wire((int)(d - duarts), chn))
    {
      nbits = 1 + (unsigned int)data_bits(c)
	+ ((c->mr1 & 0x18) == 0x10 ? 0 : 1) + ((c->mr2 & 15) < 8 ? 1 : 2);
      wire_add(c, when, c->tsr_bits, nbits, bit_time16(d, c, 0));
    }
}


/* A character has left the transmit shift register */
static void
transmit_done(int n, int chn)
{
  struct channel *c;


  c = &duarts[n].ch[chn];
  c->tsr_busy = 0;

  if ((c->mr2 >> 6) == CH_MODE_NORMAL && !uses_wire(n, chn))
    line_tx_put(2 * n + chn, c->tsr);
}


/* Runs a channel's line activity up to the given time */
static void
channel_advance(int n, int chn, uint64_t now)
{
  struct duart *d;
  struct channel *c;
  uint64_t t, ct;
  unsigned int ip;
  int mode, port, value;


  d = &duarts[n];
  c = &d->ch[chn];
  mode = c->mr2 >> 6;
  port = 2 * n + chn;

  while (c->tsr_busy && c->tsr_done <= now)
    {
      t = c->tsr_done;
      transmit_done(n, chn);

      if (c->thr_full && !c->break_pending && !tx_held(n, chn))
	transmit_load(d, chn, t);
    }

  if (c->thr_full && !c->tsr_busy && !c->break_pending && !tx_held(n, chn))
    {
      ip = (unsigned int)board_duart_inputs(n);

      if (!(c->mr2 & 0x10) || !(ip & (1u << chn)))
	transmit_load(d, chn, now);
    }

  if (c->break_pending && !c->tsr_busy && !c->breaking)
    {
      c->breaking = 1;
      c->brk_start = now;
      c->brk_end = NEVER;

      if (!uses_wire(n, chn))
	line_break(port, 1);
    }

  if (uses_wire(n, chn))
    {
      wire_receive(n, chn, now);
      return;
    }

  if (!c->rx_on)
    return;

  ct = char_time(d, c, 1);

  if (c->rx_free_at + ct < d->last)
    c->rx_free_at = d->last;

  while (1)
    {
      if (c->rx_in_break && c->rx_free_at <= now)
	{
	  c->rx_in_break = 0;
	  d->isr_latch |= chn ? ISR_DELTA_BREAK_B : ISR_DELTA_BREAK_A;
	}

      if (c->rx_free_at + ct > now || !line_rx_ready(port))
	break;

      value = line_rx_get(port);
      c->rx_free_at += ct;

      if (value == LINE_RX_BREAK)
	{
	  if (mode != CH_MODE_REMOTE)
	    {
	      rx_push(c, 0, SR_BREAK);
	      c->rx_in_break = 1;
	      d->isr_latch |= chn ? ISR_DELTA_BREAK_B : ISR_DELTA_BREAK_A;
	    }

	  continue;
	}

      if (value & LINE_RX_ERROR)
	{
	  value &= 0xff;

	  if (mode != CH_MODE_REMOTE)
	    rx_push(c, (unsigned int)value & ((1u << data_bits(c)) - 1),
		    SR_FRAMING);
	}
      else if (mode != CH_MODE_REMOTE)
	rx_frame(d, chn, make_frame(c, (unsigned int)value));

      if (mode != CH_MODE_NORMAL)
	line_tx_put(port, value);
    }
}


unsigned int
duart_read(int n, int reg)
{
  struct duart *d;
  struct channel *c;
  unsigned int value;


  d = &duarts[n];
  c = &d->ch[(reg >> 3) & 1];

  switch (reg)
    {
    case 0:
    case 8:
      value = c->mr_ptr ? c->mr2 : c->mr1;
      c->mr_ptr = 1;
      return(value);

    case 1:
    case 9:
      return(status(c));

    case 3:
    case 11:
      value = c->fifo_n ? c->fifo[0] : c->last_rx;
      rx_pop(c);
      update(n);
      return(value);

    case 4:
      value = (unsigned int)(d->ipcr & 0xf0) | (d->ip_last & 0x0f);
      d->ipcr = 0;
      update(n);
      return(value);

    case 5:
      return(interrupt_status(d));

    case 6:
      return((d->count >> 8) & 0xff);

    case 7:
      return(d->count & 0xff);

    case 12:
      return(d->ivr);

    case 13:
      return((unsigned int)board_duart_inputs(n) | 0x80);

    case 14:
      if (!d->in_reset)
	{
	  timer_start(d);
	  update(n);
	}

      return(0xff);

    case 15:
      if (!d->in_reset)
	{
	  d->isr_latch &= (unsigned char)~ISR_COUNTER;

	  if (!(d->acr & 0x40))
	    {
	      d->counting = 0;
	      d->ct_ready = 0;
	    }

	  update(n);
	}

      return(0xff);

    default:
      return(0xff);
    }
}


void
duart_write(int n, int reg, unsigned int value)
{
  struct duart *d;
  struct channel *c;
  int chn;


  d = &duarts[n];

  if (d->in_reset)
    return;

  chn = (reg >> 3) & 1;
  c = &d->ch[chn];

  switch (reg)
    {
    case 0:
    case 8:
      if (c->mr_ptr)
	c->mr2 = (unsigned char)value;
      else
	c->mr1 = (unsigned char)value;

      c->mr_ptr = 1;
      break;

    case 1:
    case 9:
      c->csr = (unsigned char)value;
      break;

    case 2:
    case 10:
      command(n, chn, value);
      break;

    case 3:
    case 11:
      if (c->tx_on)
	{
	  c->thr = (unsigned char)value;
	  c->thr_full = 1;
	  channel_advance(n, chn, cpu_now());
	}
      break;

    case 4:
      d->acr = (unsigned char)value;
      break;

    case 5:
      d->imr = (unsigned char)value;
      break;

    case 6:
      d->preset = (d->preset & 0x00ff) | (value << 8);
      break;

    case 7:
      d->preset = (d->preset & 0xff00) | value;
      break;

    case 12:
      d->ivr = (unsigned char)value;
      break;

    case 13:
      d->opcr = (unsigned char)value;
      break;

    case 14:
      d->opr |= (unsigned char)value;
      break;

    case 15:
      d->opr &= (unsigned char)~value;
      break;

    default:
      break;
    }

  if (reg == 0 || reg == 1 || reg == 8 || reg == 9)
    report_format(n, chn);
  else if (reg == 4 || reg == 6 || reg == 7)
    {
      report_format(n, 0);
      report_format(n, 1);
    }

  update(n);
}


/* Advances the timers and the serial lines of all DUARTs to now */
void
duart_advance(uint64_t now)
{
  struct duart *d;
  uint64_t x1_then, x1_now;
  unsigned long ticks;
  int n, mode;


  for (n = 0; n < 4; n++)
    {
      d = &duarts[n];

      if (now <= d->last)
	continue;

      if (d->in_reset)
	{
	  d->last = now;
	  continue;
	}

      x1_then = d->last * 36864 / 100000;
      x1_now = now * 36864 / 100000;
      mode = (d->acr >> 4) & 7;
      ticks = 0;

      if (mode == 3 || mode == 7)
	{
	  d->prescale += (unsigned int)(x1_now - x1_then);
	  ticks = d->prescale / 16;
	  d->prescale %= 16;
	}
      else if (mode == 6)
	ticks = (unsigned long)(x1_now - x1_then);
      else if ((mode == 0 || mode == 4 || mode == 5) && n < 2)
	{
	  ticks = (unsigned long)(x1_now / 2 - x1_then / 2);

	  if (mode == 5)
	    {
	      d->prescale += (unsigned int)ticks;
	      ticks = d->prescale / 16;
	      d->prescale %= 16;
	    }
	}

      if ((sim_cfg.faults & FAULT_TICK_TIMER) && n == 1)
	ticks = 0;

      if (ticks)
	timer_clock(n, ticks);

      channel_advance(n, 0, now);
      channel_advance(n, 1, now);
      d->last = now;
      update(n);
    }
}


/* An edge on IP2 of DUART 2 or 3 (DUART0's OP3): one timer clock */
void
duart_ip2_edge(int n)
{
  struct duart *d;
  int mode;


  d = &duarts[n];
  mode = (d->acr >> 4) & 7;

  if (mode == 0 || mode == 4)
    timer_clock(n, 1);
  else if (mode == 5)
    {
      d->prescale++;

      if (d->prescale >= 16)
	{
	  d->prescale = 0;
	  timer_clock(n, 1);
	}
    }

  duart_inputs_changed(n);
}


/* The board's inputs changed: latch the changes of IP0-IP3 in the IPCR */
void
duart_inputs_changed(int n)
{
  struct duart *d;
  unsigned int ip, changed;


  d = &duarts[n];
  ip = (unsigned int)board_duart_inputs(n) & 0x0f;
  changed = ip ^ d->ip_last;

  if (!changed)
    return;

  d->ip_last = (unsigned char)ip;

  if (d->in_reset)
    return;

  d->ipcr |= (unsigned char)(changed << 4);
  update(n);
}


unsigned int
duart_output_pins(int n)
{
  return(duarts[n].pins);
}
