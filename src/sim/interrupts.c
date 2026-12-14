/*
**
**  interrupts.c - ds200sim: the interrupt priority encoder
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The board's 74LS148 encoders and 74LS244 vector driver supply every
** vector (VPA is never asserted, so there are no autovectors): the
** vector is 0x40 + 8 * level + source, and within a level the highest
** numbered source wins.  Each source is a level, not an edge: it stays
** asserted until its device withdraws it.  The level 7 acknowledge also
** clears the parity error flip-flop.
**
*/

#include "sim.h"
#include "m68k.h"

void irq_reset(void);
void irq_set(int, int, int);
void irq_update(void);
int irq_acknowledge(int);
int irq_level(void);

static unsigned char sources[8];
static int current_level;


void
irq_reset(void)
{
  int i;


  for (i = 0; i < 8; i++)
    sources[i] = 0;

  current_level = 0;
  m68k_set_irq(0);
}


/* Asserts or withdraws one source of one level */
void
irq_set(int level, int source, int active)
{
  if (active)
    sources[level] |= (unsigned char)(1 << source);
  else
    sources[level] &= (unsigned char)~(1 << source);
}


/*
** Presents the highest asserted level to the CPU.  Musashi looks at its
** interrupt input when a slice starts (and when the SR changes), so a
** rising level ends the current slice to be taken at once.
*/
void
irq_update(void)
{
  int level;


  level = irq_level();

  if (level != current_level)
    {
      if (level > current_level)
	cpu_end_slice();

      current_level = level;
      m68k_set_irq((unsigned int)level);
    }
}


/* The interrupt acknowledge cycle: returns the vector */
int
irq_acknowledge(int level)
{
  int source;


  board_sync();

  if (level == IRQ_LEVEL_PARITY && cpu_parity_pending())
    {
      cpu_parity_clear();
      irq_update();
      return(0x40 + 8 * IRQ_LEVEL_PARITY + IRQ_SRC_PARITY);
    }

  for (source = 7; source >= 0; source--)
    if (sources[level] & (1 << source))
      return(0x40 + 8 * level + source);


  sim_verbose("spurious interrupt at level %d", level);

  return((int)M68K_INT_ACK_SPURIOUS);
}


int
irq_level(void)
{
  int level;


  for (level = 7; level > 0; level--)
    if (sources[level])
      return(level);



  return(0);
}
