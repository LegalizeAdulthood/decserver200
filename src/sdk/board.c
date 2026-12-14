/*
**
**  board.c - DECserver 200 board set-up and control
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** ds200_init() is called by crt0.S at interrupt level 5, with the
** refresh interrupt already running on the vector this library installed.
** It programs the DUART timers and output ports, sets the config latch,
** stops the LANCE and leaves the serial ports polled.
**
*/

#include "ds200/ds200.h"

void ds200_init(void);
void ds200_restart(void);
void ds200_halt(void);
unsigned long ds200_ram_size(void);
unsigned char *ds200_param_block(void);
int ds200_is_router(void);
int ds200_has_modem_control(void);
void ds200_latch_write(unsigned char);
void ds200_latch_set(unsigned char);
void ds200_latch_clear(unsigned char);
unsigned char ds200_latch_get(void);
void ds200_led(int);
void ds200_network_led(int);
unsigned short ds200_ipl(int);
void ds200_ipl_restore(unsigned short);
void ds200_delay_ticks(unsigned long);
unsigned char ds200_nvram_read(int);
int ds200_nvram_write(int, unsigned char);
void ds200_ethernet_address(unsigned char *);
void ds200_set_vector(int, ds200_handler);
void ds200_exception(unsigned long, unsigned short *);

/* The DUART0 timer preset for the DRAM refresh: about 3.8 ms */
#define REFRESH_PRESET  0x1b50

/* The DUART1 timer preset for the 100 Hz tick */
#define TICK_PRESET     0x47e0

volatile unsigned long ds200_ticks;
static unsigned char latch_shadow;


void
ds200_init(void)
{
  int n;


  /*
   ** Output ports: OP4-OP7 become plain outputs, held high (inactive),
   ** so that the receive and transmit interrupt requests stay quiet; the
   ** parity-forcing outputs of DUARTs 0 and 2 stay high; OP3 of DUARTs 0
   ** and 1 carries the timer.  DUART2's OP3 (the watchdog) and DUART3's
   ** OP2 (RAM at address 0) and OP3 (the LED) stay plain outputs.
   */
  for (n = 0; n < 4; n++)
    {
      DS200_DUART(n, DUART_IMR) = 0;
      DS200_DUART(n, DUART_ROPBC) = 0xf0;
    }

  DS200_DUART(0, DUART_ROPBC) = DUART0_OP2_SET_HBT_PAR;
  DS200_DUART(2, DUART_ROPBC) = DUART2_OP2_SET_LBT_PAR | DUART2_OP3_WATCH_DOG;
  DS200_DUART(0, DUART_OPCR) = DUART_OPCR_OP3_TIMER;
  DS200_DUART(1, DUART_OPCR) = DUART_OPCR_OP3_TIMER;
  DS200_DUART(2, DUART_OPCR) = 0;
  DS200_DUART(3, DUART_OPCR) = 0;

  /* The refresh timer (DUART0) and the tick (DUART1) */
  DS200_DUART(0, DUART_ACR) = DUART_ACR_BRG_SET2 | DUART_ACR_TIMER_IP2;
  DS200_DUART(0, DUART_CTUR) = REFRESH_PRESET >> 8;
  DS200_DUART(0, DUART_CTLR) = REFRESH_PRESET & 0xff;
  (void)DS200_DUART(0, DUART_STARTC);
  DS200_DUART(1, DUART_ACR) = DUART_ACR_BRG_SET2 | DUART_ACR_TIMER_IP2;
  DS200_DUART(1, DUART_CTUR) = TICK_PRESET >> 8;
  DS200_DUART(1, DUART_CTLR) = TICK_PRESET & 0xff;
  (void)DS200_DUART(1, DUART_STARTC);
  DS200_DUART(2, DUART_ACR) = DUART_ACR_BRG_SET2;
  DS200_DUART(3, DUART_ACR) = DUART_ACR_BRG_SET2;

  /*
   ** The config latch: normal operation (not the loopback test mode), no
   ** watchdog reset, parity checking off (RAM that has never been written
   ** may hold bad parity), and the front panel LEDs following the
   ** self-test LED signal.  A rising edge on bit 3 re-arms the watchdog
   ** flip-flop.
   */
  ds200_latch_write(LATCH_LED_SEL0 | LATCH_RESET_DIS | LATCH_NORMAL);
  ds200_latch_set(LATCH_WARM_STRT_CLR);
  ds200_latch_clear(LATCH_WARM_STRT_CLR);

  /* Stop the LANCE; the ROM leaves it stopped, but be sure. */
  DS200_LANCE_RAP = LANCE_CSR0;
  DS200_LANCE_RDP = LANCE_CSR0_STOP;

  ds200_led(1);
}


void
ds200_restart(void)
{
  unsigned char *pb;
  unsigned short offset;
  void (*entry)(void);


  ds200_ipl(7);
  pb = ds200_param_block();
  offset = (unsigned short)(pb[PB_ROM_RESTART] << 8 | pb[PB_ROM_RESTART + 1]);
  entry = (void (*)(void))(DS200_ROM_BASE + offset);
  entry();

  while (1)
    ;
}


void
ds200_halt(void)
{
  ds200_ipl(5);

  while (1)
    __asm__ volatile ("stop #0x2500");
}


unsigned long
ds200_ram_size(void)
{
  unsigned char ip1, ip2;


  ip1 = DS200_DUART(1, DUART_IP);
  ip2 = DS200_DUART(2, DUART_IP);

  if ((ip1 & DUART1_IP6_NOT_512K) == 0)
    return(0x80000);

  if ((ip2 & DUART2_IP6_NOT_384K) == 0)
    return(0x60000);

  return(0x40000);
}


unsigned char *
ds200_param_block(void)
{
  return((unsigned char *)(ds200_ram_size() - 0x100));
}


int
ds200_is_router(void)
{
  return((DS200_DUART(1, DUART_IP) & DUART1_IP4_SERVER) == 0);
}


int
ds200_has_modem_control(void)
{
  return((DS200_DUART(1, DUART_IP) & DUART1_IP5_RS232) != 0);
}


void
ds200_latch_write(unsigned char value)
{
  latch_shadow = value;
  DS200_CONFIG_LATCH = value;
}


void
ds200_latch_set(unsigned char bits)
{
  ds200_latch_write(latch_shadow | bits);
}


void
ds200_latch_clear(unsigned char bits)
{
  ds200_latch_write(latch_shadow & (unsigned char)~bits);
}


unsigned char
ds200_latch_get(void)
{
  return(latch_shadow);
}


void
ds200_led(int on)
{
  if (on)
    DS200_DUART(3, DUART_SOPBC) = DUART3_OP3_LED;
  else
    DS200_DUART(3, DUART_ROPBC) = DUART3_OP3_LED;
}


void
ds200_network_led(int on)
{
  if (on)
    ds200_latch_set(LATCH_SET_LED);
  else
    ds200_latch_clear(LATCH_SET_LED);
}


unsigned short
ds200_ipl(int level)
{
  unsigned short sr, new_sr;


  __asm__ volatile ("move.w %%sr,%0":"=d" (sr));
  new_sr = (unsigned short)((sr & 0xf8ff) | ((level & 7) << 8));
  __asm__ volatile ("move.w %0,%%sr"::"d" (new_sr):"memory");

  return(sr);
}


void
ds200_ipl_restore(unsigned short sr)
{
  __asm__ volatile ("move.w %0,%%sr"::"d" (sr):"memory");
}


void
ds200_delay_ticks(unsigned long ticks)
{
  unsigned long start;


  start = ds200_ticks;

  while (ds200_ticks - start < ticks)
    ;
}


unsigned char
ds200_nvram_read(int offset)
{
  return(DS200_NVRAM(offset));
}


/*
** A write to the 2816A must be armed first: the rising edge of DUART1
** OP2 (setting, then resetting the output port bit) toggles the write
** enable flip-flop, which lets exactly one write through.  The EEPROM
** then needs up to 10 ms.  Returns 0, or -1 if the byte does not read
** back.
*/
int
ds200_nvram_write(int offset, unsigned char value)
{
  if (DS200_NVRAM(offset) == value)
    return(0);

  DS200_DUART(1, DUART_SOPBC) = DUART1_OP2_EEPROM_WRT;
  DS200_DUART(1, DUART_ROPBC) = DUART1_OP2_EEPROM_WRT;
  DS200_NVRAM(offset) = value;
  ds200_delay_ticks(2);

  if (DS200_NVRAM(offset) != value)
    return(-1);

  return(0);
}


void
ds200_ethernet_address(unsigned char *address)
{
  int n;


  for (n = 0; n < 6; n++)
    address[n] = DS200_ENET_PROM(n);
}


void
ds200_set_vector(int vector, ds200_handler handler)
{
  volatile unsigned long *table;


  table = (volatile unsigned long *)0;
  table[vector] = (unsigned long)handler;
}


/*
** Called by crt0.S for any exception without a handler of its own, with
** the vector number and the exception frame.  Bus and address errors
** have four more words before the status register and the PC.
*/
void
ds200_exception(unsigned long vector, unsigned short *frame)
{
  unsigned long pc;


  if (vector == DS200_VEC_BUS_ERROR || vector == DS200_VEC_ADDRESS_ERROR)
    frame += 4;

  pc = (unsigned long)frame[1] << 16 | frame[2];
  ds200_printf("\r\nException: vector 0x%x, PC 0x%x, SR 0x%x\r\n",
	       (unsigned int)vector, (unsigned int)pc,
	       (unsigned int)frame[0]);
  ds200_halt();
}
