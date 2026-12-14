/*
**
**  gatearray.c - ds200sim: the DC7053B modem control gate array
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** Six registers at 0x1000a1-0x1000ab, one bit per port (bit p-1 = port
** p): DTR and DSRS are outputs, DSR, DCD, RI and SMI inputs.  Each input
** register has its own change interrupt at level 4 (sources 0 DSR, 1 DCD,
** 2 RI and 4 SMI), raised when any of its bits changes and withdrawn when
** the register is read.  In test mode (config latch bit 4 clear) DTR
** loops back to DSR and DCD, and DSRS to SMI and RI, as the self test
** expects (inferred).  A loopback connector on a port does the same for
** that port.  Otherwise DSR, DCD and RI are the port's line (line.c):
** a host serial device's own inputs, or for the other backends DSR and
** DCD asserted while something is connected (unless --no-modem-signals is
** given) and RI off; SMI stays off.  DTR is passed to the line.  The chip
** is fitted only on the RS-232 build; on the DEC423 build its registers
** read as 0xff.
**
*/

#include "sim.h"

#define GA_DTR          0
#define GA_DSRS         1
#define GA_DSR          2
#define GA_DCD          3
#define GA_RI           4
#define GA_SMI          5

void gatearray_init(int);
void gatearray_reset(void);
static void dtr_out(void);
static unsigned int input(int);
unsigned int gatearray_read(int);
void gatearray_write(int, unsigned int);
void gatearray_inputs_changed(void);

static int present;
static unsigned int regs[6];

/* The interrupt source of each input register */
static const int irq_source[6] = { -1, -1, IRQ_SRC_DSR, IRQ_SRC_DCD,
  IRQ_SRC_RI, IRQ_SRC_SMI
};


void
gatearray_init(int fitted)
{
  present = fitted;
  gatearray_reset();
}


/* WARM_CLR and power-up: the outputs are cleared */
void
gatearray_reset(void)
{
  int r;


  regs[GA_DTR] = 0;
  regs[GA_DSRS] = 0;
  dtr_out();

  for (r = GA_DSR; r <= GA_SMI; r++)
    {
      regs[r] = input(r);
      irq_set(IRQ_LEVEL_MODEM, irq_source[r], 0);
    }
}


/* Gives each port's line its DTR */
static void
dtr_out(void)
{
  int port;


  if (!present)
    return;

  for (port = 0; port < 8; port++)
    line_set_dtr(port, (int)(regs[GA_DTR] >> port) & 1);
}


/* The present state of an input register */
static unsigned int
input(int r)
{
  unsigned int value;
  int port;


  if (board_test_mode())
    {
      if (r == GA_DSR || r == GA_DCD)
	return(regs[GA_DTR]);
      return(regs[GA_DSRS]);
    }

  value = 0;

  for (port = 0; port < 8; port++)
    {
      if (line_loopback(port))
	{
	  if (r == GA_DSR || r == GA_DCD)
	    value |= regs[GA_DTR] & (1u << port);
	  else
	    value |= regs[GA_DSRS] & (1u << port);
	}
      else if (r == GA_DSR)
	value |= (unsigned int)line_signal(port, LINE_SIG_DSR) << port;
      else if (r == GA_DCD)
	value |= (unsigned int)line_signal(port, LINE_SIG_DCD) << port;
      else if (r == GA_RI)
	value |= (unsigned int)line_signal(port, LINE_SIG_RI) << port;
    }

  return(value);
}


unsigned int
gatearray_read(int r)
{
  if (!present || r < 0 || r > GA_SMI)
    return(0xff);

  gatearray_inputs_changed();

  if (r >= GA_DSR)
    irq_set(IRQ_LEVEL_MODEM, irq_source[r], 0);
  return(regs[r]);
}


void
gatearray_write(int r, unsigned int value)
{
  if (!present || r > GA_DSRS)
    return;

  regs[r] = value & 0xff;

  if (r == GA_DTR)
    dtr_out();

  gatearray_inputs_changed();
}


/* Samples the inputs; a change raises that register's interrupt */
void
gatearray_inputs_changed(void)
{
  unsigned int value;
  int r;


  if (!present)
    return;

  for (r = GA_DSR; r <= GA_SMI; r++)
    {
      value = input(r);

      if (value != regs[r])
	{
	  regs[r] = value;
	  irq_set(IRQ_LEVEL_MODEM, irq_source[r], 1);
	}
    }

  irq_update();
}
