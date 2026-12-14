/*
**
**  eeprom.c - ds200sim: the 2816A EEPROM (the NVRAM) and its write arm
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** 2 KB, one byte on each odd address from 0x80001.  A toggle flip-flop
** guards it: a rising edge of DUART1's OP2 arms it (a second edge disarms
** it), the next write goes through and disarms it, and DUART0 IP5 reads
** low while it is armed.
** Unarmed writes are ignored.  A write takes effect at once (the real
** part takes up to 10 ms, which the firmware allows for).  The contents
** are kept in a file given by --nvram, and every write goes to the file
** at once; without --nvram the contents are lost at exit.
**
** A new NVRAM (a missing file, or one that is all 0xff) is an erased part
** as it would have come to the factory: all 0xff, except that the
** hardware revision bytes 0xb9 and 0xba and their checksum byte 0xbb,
** which the factory set and nothing in the firmware writes, are set to
** revision "A.A" (0, 0, 0).  The main loop then holds the reset switch at
** power-up, so that the boot ROM writes the factory defaults.
**
*/

#include <errno.h>
#include <string.h>

#include "sim.h"

void eeprom_close(void);
int eeprom_init(const char *);
unsigned int eeprom_read(int);
void eeprom_write(int, unsigned int);
void eeprom_arm(void);
int eeprom_armed(void);
int eeprom_fresh(void);
void eeprom_report_errlog(void);

static unsigned char data[SIM_NVRAM_SIZE];
static FILE *file;
static int armed, fresh;


void
eeprom_close(void)
{
  if (file != NULL)
    {
      fclose(file);
      file = NULL;
    }
}


int
eeprom_init(const char *path)
{
  size_t got;
  int i;


  memset(data, 0xff, sizeof(data));
  armed = 0;
  fresh = 1;
  got = sizeof(data);

  if (path != NULL)
    {
      file = fopen(path, "r+b");

      if (file == NULL && errno == ENOENT)
	file = fopen(path, "w+b");

      if (file == NULL)
	{
	  sim_message("cannot open the NVRAM file %s: %s", path,
		      strerror(errno));
	  return(-1);
	}

      got = fread(data, 1, sizeof(data), file);

      if (got < sizeof(data))
	memset(data + got, 0xff, sizeof(data) - got);

      for (i = 0; i < SIM_NVRAM_SIZE; i++)
	if (data[i] != 0xff)
	  fresh = 0;
    }

  if (fresh)
    {
      data[0xb9] = 0;
      data[0xba] = 0;
      data[0xbb] = 0;
    }

  if (file != NULL && (fresh || got < sizeof(data)))
    {
      fseek(file, 0, SEEK_SET);
      fwrite(data, 1, sizeof(data), file);
      fflush(file);
    }

  if (sim_cfg.faults & FAULT_NVRAM_CHECKSUM)
    data[0x10] ^= 0x5a;

  return(0);
}


unsigned int
eeprom_read(int n)
{
  return(data[n & (SIM_NVRAM_SIZE - 1)]);
}


void
eeprom_write(int n, unsigned int value)
{
  n &= SIM_NVRAM_SIZE - 1;

  if (!armed)
    {
      sim_verbose("NVRAM: unarmed write of %02x to byte %03x ignored",
		  value, n);
      return;
    }

  armed = 0;
  data[n] = (unsigned char)value;

  if (file != NULL)
    {
      fseek(file, n, SEEK_SET);
      fputc((int)value, file);
      fflush(file);
    }
}


/*
** The rising edge of EEPROM_WRT_H (DUART1 OP2) toggles the flip-flop:
** self test 14, on its later passes, disarms the EEPROM with a second
** pulse instead of writing.
*/
void
eeprom_arm(void)
{
  armed = !armed;
}


int
eeprom_armed(void)
{
  return(armed);
}


/* Whether the NVRAM was erased when the simulator started */
int
eeprom_fresh(void)
{
  return(fresh);
}


/* Reports the boot ROM's self-test failure log (NVRAM bytes 0xa5-0xae) */
void
eeprom_report_errlog(void)
{
  unsigned long d1, d2;
  int i;


  if (data[0xa5] == 0 || data[0xa5] == 0xff)
    {
      sim_message("NVRAM error log: no self-test failure logged");
      return;
    }

  d1 = 0;
  d2 = 0;

  for (i = 3; i >= 0; i--)
    {
      d1 = d1 << 8 | data[0xa7 + i];
      d2 = d2 << 8 | data[0xab + i];
    }

  sim_message("NVRAM error log: self test %02x failed, code %02x, "
	      "d1 %08lx, d2 %08lx", data[0xa5], data[0xa6], d1, d2);
}
