/*
**
**  main.c - a starting point for a DECserver 200 program
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** Loaded by the boot ROM over the Ethernet with MOP in place of
** PR0801ENG.SYS.  It prints what it knows about the unit on the console
** port, blinks the self-test LED, and echoes what is typed; CTRL/R
** restarts the unit (which loads again), CTRL/T shows the time.
**
*/

#include "ds200/ds200.h"

int main(void);


int
main(void)
{
  unsigned char address[6];
  unsigned char *pb;
  unsigned long last;
  const char *model, *lines;
  int c, led;


  ds200_ethernet_address(address);
  pb = ds200_param_block();
  ds200_printf("\r\n\r\nHello from the DECserver 200!\r\n\r\n");
  ds200_printf("Ethernet address  %02x-%02x-%02x-%02x-%02x-%02x\r\n",
	       address[0], address[1], address[2], address[3], address[4],
	       address[5]);
  ds200_printf("RAM               %lu KB\r\n", ds200_ram_size() / 1024);
  model = "DECserver";
  lines = "DEC423";

  if (ds200_is_router())
    model = "DECrouter";

  if (ds200_has_modem_control())
    lines = "RS-232 with modem control";

  ds200_printf("Model             %s, %s\r\n", model, lines);
  ds200_printf("Self-test results 0x%08lx\r\n",
	       (unsigned long)pb[PB_TEST_RESULTS] << 24 |
	       (unsigned long)pb[PB_TEST_RESULTS + 1] << 16 |
	       (unsigned long)pb[PB_TEST_RESULTS + 2] << 8 |
	       pb[PB_TEST_RESULTS + 3]);
  ds200_printf("Load host         %02x-%02x-%02x-%02x-%02x-%02x\r\n",
	       pb[PB_LOAD_HOST], pb[PB_LOAD_HOST + 1], pb[PB_LOAD_HOST + 2],
	       pb[PB_LOAD_HOST + 3], pb[PB_LOAD_HOST + 4],
	       pb[PB_LOAD_HOST + 5]);
  ds200_printf("\r\nType away; CTRL/T for the time, CTRL/R to restart.\r\n");

  last = ds200_ticks;
  led = 1;

  while (1)
    {
      if (ds200_ticks - last >= 50)
	{
	  last = ds200_ticks;
	  led = !led;
	  ds200_led(led);
	}

      if (!ds200_kbhit())
	continue;

      c = ds200_getc() & 0x7f;

      if (c == 0x12)
	break;

      if (c == 0x14)
	ds200_printf("\r\n[%lu.%02lu s]\r\n", ds200_ticks / 100,
		     ds200_ticks % 100);
      else if (c == '\r')
	ds200_puts("\r\n");
      else
	ds200_putc(c);
    }

  ds200_printf("\r\nRestarting.\r\n");
  ds200_delay_ticks(10);

  return(0);
}
