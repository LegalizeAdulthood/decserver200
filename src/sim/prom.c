/*
**
**  prom.c - ds200sim: the Ethernet address PROM
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** An 82S123, 32 bytes on odd addresses from 0x1c0001, in DEC's format:
** the six address bytes, a two-byte checksum (high byte first: the three
** address words, high byte first, added with end-around carry after
** rotating the sum left one bit, 0xffff counting as 0), those eight bytes
** in reverse order, and the test pattern ff 00 55 aa ff 00 55 aa twice.
** Self test 12 checks it.  The address comes from --ethernet; the
** prom-checksum fault spoils the checksum.
**
*/

#include "sim.h"

void prom_init(const unsigned char *, int);
unsigned int prom_read(int);

static unsigned char prom[SIM_PROM_SIZE];

/* The test pattern of the last 16 bytes */
static const unsigned char pattern[8] = {
  0xff, 0x00, 0x55, 0xaa, 0xff, 0x00, 0x55, 0xaa
};


void
prom_init(const unsigned char *address, int bad_checksum)
{
  unsigned int sum;
  int i;


  sum = 0;

  for (i = 0; i < 6; i++)
    prom[i] = address[i];

  for (i = 0; i < 6; i += 2)
    {
      sum <<= 1;

      if (sum > 0xffff)
	sum = (sum & 0xffff) + 1;

      sum += (unsigned int)address[i] << 8 | address[i + 1];

      if (sum > 0xffff)
	sum = (sum & 0xffff) + 1;
    }

  if (sum == 0xffff)
    sum = 0;

  if (bad_checksum)
    sum ^= 0x0101;

  prom[6] = (unsigned char)(sum >> 8);
  prom[7] = (unsigned char)sum;

  for (i = 0; i < 8; i++)
    prom[8 + i] = prom[7 - i];

  for (i = 0; i < 16; i++)
    prom[16 + i] = pattern[i & 7];
}


unsigned int
prom_read(int n)
{
  return(prom[n & (SIM_PROM_SIZE - 1)]);
}
