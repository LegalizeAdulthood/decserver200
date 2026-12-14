/*
**
**  latch.c - ds200sim: the config latch, the watchdog and the front panel
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The config latch (0x1000c1) is a write-only 74LS273, cleared at power-up
** and by WARM_CLR.  Its bit 7 input is tied high, so any write sets it,
** which releases the DUARTs from reset.
**
** The watchdog flip-flop is set at power-up and by a rising edge of
** latch bit 3 (unless WATCH_DOG_L, DUART2's OP3, is still low), and
** cleared by WATCH_DOG_L low; its output is WARM_START_L on DUART0 IP6.
** When the flip-flop is clear and latch bit 2 (RESET_DIS) is clear, a
** one-shot makes WARM_CLR: the latch is cleared (so the DUARTs are reset),
** the LANCE and the gate array are reset, and the CPU takes a bus error.
**
** The front panel has four LEDs: power, DIAG and SOFT (selected by latch
** bits 1-0 through a 74LS153, following LED_H, DUART3's OP3, or lit) and
** the network LED (latch bit 5, or a frame received).  Their changes are
** reported on stderr with the --leds option, at most twenty times per
** simulated second.
**
*/

#include "sim.h"

void latch_power_up(void);
void latch_write(unsigned int);
unsigned int latch_value(void);
static void check_warm_clear(void);
void latch_warm_clear(void);
void watchdog_input(int);
int watchdog_warm_start(void);
static int leds(void);
void led_update(void);
void led_report(int);
void led_network_pulse(void);

static unsigned int latch;
static int flip_flop, watch_dog_l, warm_condition;
static int led_state, led_reported;
static uint64_t network_until;


void
latch_power_up(void)
{
  latch = 0;
  flip_flop = 1;
  watch_dog_l = 1;
  warm_condition = 0;
  led_state = -1;
  led_reported = -1;
  network_until = 0;
  duart_hold_reset(1);
}


void
latch_write(unsigned int value)
{
  unsigned int old;
  int n;


  old = latch;
  latch = value | LATCH_DUART_RUN;

  if (!(old & LATCH_DUART_RUN))
    duart_hold_reset(0);

  if ((latch & LATCH_WARM_STRT_CLR) && !(old & LATCH_WARM_STRT_CLR)
      && watch_dog_l)
    flip_flop = 1;

  if ((latch ^ old) & LATCH_NORMAL)
    {
      for (n = 0; n < 4; n++)
	duart_inputs_changed(n);

      gatearray_inputs_changed();
    }

  check_warm_clear();
  led_update();
}


unsigned int
latch_value(void)
{
  return(latch);
}


/* The one-shot fires when the flip-flop is clear without RESET_DIS */
static void
check_warm_clear(void)
{
  int condition;


  condition = !flip_flop && !(latch & LATCH_RESET_DIS);

  if (condition && !warm_condition)
    {
      warm_condition = 1;
      latch_warm_clear();
    }
  else
    warm_condition = condition;
}


/* WARM_CLR: clear the latch, reset the DUARTs, the LANCE and the gate array */
void
latch_warm_clear(void)
{
  sim_verbose("watchdog: WARM_CLR and bus error at PC %06x", cpu_pc());
  latch = 0;
  duart_hold_reset(1);
  lance_reset();
  gatearray_reset();
  led_update();
  cpu_bus_error_request();
}


/* WATCH_DOG_L, DUART2 OP3: low clears the flip-flop */
void
watchdog_input(int level)
{
  watch_dog_l = level;

  if (!level && flip_flop)
    {
      flip_flop = 0;
      check_warm_clear();
    }
}


/* WARM_START_L, DUART0 IP6: the flip-flop */
int
watchdog_warm_start(void)
{
  return(flip_flop);
}


/* The LEDs as bits: 0 power, 1 DIAG, 2 SOFT, 3 network */
static int
leds(void)
{
  int led_h, state;


  led_h = !(duart_output_pins(3) & 0x08);
  state = 1;

  switch (latch & 3)
    {
    case 0:
      state |= led_h << 1;
      break;

    case 1:
      state |= led_h << 1 | led_h << 2;
      break;

    case 2:
      state |= 2 | led_h << 2;
      break;

    default:
      state |= led_h << 1 | 4;
      break;
    }

  if ((latch & LATCH_SET_LED) || cpu_now() < network_until)
    state |= 8;

  return(state);
}


void
led_update(void)
{
  led_state = leds();
}


/* Reports the LEDs if they changed since the last report (or always) */
void
led_report(int force)
{
  int state;


  state = leds();

  if (!force && (!sim_cfg.leds || state == led_reported))
    return;

  led_reported = state;
  sim_message("LEDs: power %s, DIAG %s, SOFT %s, network %s",
	      state & 1 ? "on" : "off", state & 2 ? "on" : "off",
	      state & 4 ? "on" : "off", state & 8 ? "on" : "off");
}


/* A frame was received: the one-shot lights the network LED briefly */
void
led_network_pulse(void)
{
  network_until = cpu_now() + SIM_CPU_HZ / 20;
}
