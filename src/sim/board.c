/*
**
**  board.c - ds200sim: the wiring of the main board
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The DUARTs' spare input and output pins carry most of the board's
** control signals (docs/hardware.md).  This module connects them: the
** straps and switches on the input ports, the CTS inputs (which read the
** RTS outputs in test mode), the clock of the DUART 2 and 3 timers
** (DUART0's OP3), the interrupt requests on OP3-OP7, the watchdog, the
** EEPROM write arm, the forced bad parity, the RAM enable and the LED.
** It also brings all devices up to the current simulated time.
**
*/

#include "sim.h"

void board_init(void);
void board_power_up(void);
void board_sync(void);
void board_sync_to(uint64_t);
int board_duart_inputs(int);
void board_duart_outputs(int, unsigned int, unsigned int);
int board_cts(int);
int board_test_mode(void);

static int syncing;


void
board_init(void)
{
  syncing = 0;
}


/* Power-up: everything is reset and the latch holds the DUARTs in reset */
void
board_power_up(void)
{
  irq_reset();
  duart_init();
  latch_power_up();
  lance_reset();
  gatearray_reset();
  cpu_power_up();
  irq_update();
}


/* Brings every device up to the current time */
void
board_sync(void)
{
  board_sync_to(cpu_now());
}


void
board_sync_to(uint64_t now)
{
  if (syncing)
    return;

  syncing = 1;
  duart_advance(now);
  lance_advance(now);
  net_advance(now);
  syncing = 0;
  irq_update();
}


/* The input port pins of a DUART, IP0-IP6, 1 = high */
int
board_duart_inputs(int n)
{
  int ip;


  ip = 0x7c | board_cts(2 * n) | board_cts(2 * n + 1) << 1;

  switch (n)
    {
    case 0:
      if (sim_cfg.reset_switch && cpu_now() < SIM_CPU_HZ)
	ip &= ~0x10;

      if (eeprom_armed())
	ip &= ~0x20;

      if (!watchdog_warm_start())
	ip &= ~0x40;
      break;

    case 1:
      if (sim_cfg.router)
	ip &= ~0x10;

      if (sim_cfg.dec423)
	ip &= ~0x20;

      if (sim_cfg.memory_kb == 512)
	ip &= ~0x40;
      break;

    case 2:
    case 3:
      if (!(duart_output_pins(0) & 0x08))
	ip &= ~0x04;

      if (n == 2)
	{
	  if (sim_cfg.mfg_mode)
	    ip &= ~0x10;

	  if (sim_cfg.memory_kb == 384)
	    ip &= ~0x40;
	}
      break;

    default:
      break;
    }

  return(ip);
}


/* A DUART's output pins changed from old to pins */
void
board_duart_outputs(int n, unsigned int old, unsigned int pins)
{
  unsigned int changed;


  changed = old ^ pins;

  if (changed & 0x03)
    {
      line_set_rts(2 * n, !(pins & 0x01));
      line_set_rts(2 * n + 1, !(pins & 0x02));
      duart_inputs_changed(n);
    }

  if (changed & 0x04)
    switch (n)
      {
      case 0:
	cpu_set_parity_invert(0, !(pins & 0x04));
	break;

      case 1:
	if (pins & 0x04)
	  eeprom_arm();
	break;

      case 2:
	cpu_set_parity_invert(1, !(pins & 0x04));
	break;

      default:
	cpu_set_ram_enable(!(pins & 0x04));
	break;
      }


  if (changed & 0x08)
    switch (n)
      {
      case 0:
	irq_set(IRQ_LEVEL_REFRESH, IRQ_SRC_REFRESH, !(pins & 0x08));

	if (pins & 0x08)
	  {
	    duart_ip2_edge(2);
	    duart_ip2_edge(3);
	  }
	else
	  {
	    duart_inputs_changed(2);
	    duart_inputs_changed(3);
	  }
	break;

      case 1:
	irq_set(IRQ_LEVEL_TICK, IRQ_SRC_TICK, !(pins & 0x08));
	break;

      case 2:
	watchdog_input((pins & 0x08) != 0);
	break;

      default:
	led_update();
	break;
      }


  if (changed & 0x10)
    irq_set(IRQ_LEVEL_RX, 2 * n, !(pins & 0x10));

  if (changed & 0x20)
    irq_set(IRQ_LEVEL_RX, 2 * n + 1, !(pins & 0x20));

  if (changed & 0x40)
    irq_set(IRQ_LEVEL_TX, 2 * n, !(pins & 0x40));

  if (changed & 0x80)
    irq_set(IRQ_LEVEL_TX, 2 * n + 1, !(pins & 0x80));
}


/*
** The CTS input of a port (0-7), as a pin level: low (0) is asserted.  In
** test mode, or with a loopback connector, it reads the same channel's RTS
** output; otherwise it is the line's (line.c): a host serial device's own
** CTS, or for the other backends asserted while something is connected.
*/
int
board_cts(int port)
{
  if (board_test_mode() || line_loopback(port))
    return((int)(duart_output_pins(port / 2) >> (port & 1)) & 1);
  return(line_signal(port, LINE_SIG_CTS) ? 0 : 1);
}


/* Config latch bit 4 clear: the modem and RTS/CTS loopback test mode */
int
board_test_mode(void)
{
  return(!(latch_value() & LATCH_NORMAL));
}
