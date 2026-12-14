/*
**
**  cpu.c - ds200sim: the 68000, its bus and the memory map
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The 68000 is Musashi's, run as a 68000 at 10 MHz in short slices.
** This module supplies the memory callbacks Musashi calls: the RAM in
** 128 KB banks (absent banks read as 0xffff and ignore writes), the ROM
** at 0x180000 and, until DUART3 OP2 enables the RAM, also at address 0
** (where writes are ignored),
** the EEPROM, the I/O page with the DUARTs, the LANCE, the modem gate
** array and the config latch, and the Ethernet address PROM.  Byte-wide
** devices sit on odd addresses; the even byte of their words reads as
** 0xff.  Every I/O access first brings the devices up to the current
** simulated time.
**
** RAM parity is kept as one flag per byte: set when the byte was written
** while DUART0 OP2 (high bytes) or DUART2 OP2 (low bytes) forced bad
** parity.  With parity checking on (config latch bit 6), reading such a
** byte sets the parity error flip-flop, which interrupts at level 7 and
** resets the LANCE; the level 7 acknowledge clears it.
**
** Musashi counts the 68000's own clocks, four for each bus cycle.  The
** board adds wait states: two on every CPU access (a six-clock, 600 ns
** bus cycle).  Musashi also reads one word fewer than a 68000 when a
** one-word instruction (a short branch, RTS, JMP (An)...) changes the
** flow (the 68000 refills its prefetch queue, and the word it had already
** fetched is wasted), and two fewer when DBF falls through (Musashi does
** not read the displacement).  Those reads are added too.  The firmware's timing checks need all of this: the delay loop of
** self test 06 (146 clocks and 30 bus cycles a step) must see the first
** DUART0 timer interrupt, 3.80 ms after the start, between steps 181 and
** 187, which holds for two wait states (206 clocks a step, 184 steps)
** and for no other number.  The wait states are inferred from the
** firmware; the drawings do not show the DTACK timing.
**
** The watchdog's WARM_CLR asserts BERR.  Musashi's m68k_pulse_bus_error()
** builds a 68010 frame and can only be called from inside a memory
** access, so the bus error is taken here instead, between slices, with
** the 68000's own seven-word group 0 frame.
**
*/

#include <stdlib.h>
#include <string.h>

#include "sim.h"
#include "m68k.h"

/* Wait states on every CPU bus cycle */
#define WAIT_STATES     2

int cpu_init(void);
static int load_rom_half(const char *, int);
void cpu_power_up(void);
uint64_t cpu_now(void);
int cpu_run_slice(int);
void cpu_bus_error(void);
void cpu_bus_error_request(void);
void cpu_end_slice(void);
void cpu_set_ram_enable(int);
void cpu_set_parity_invert(int, int);
void cpu_parity_clear(void);
int cpu_parity_pending(void);
static void parity_error(void);
static void undecoded(uint32_t, int);
static uint32_t decode(uint32_t);
static unsigned int io_read(uint32_t);
static void io_write(uint32_t, unsigned int);
static unsigned int bus_read_8(uint32_t);
static unsigned int bus_read_16(uint32_t);
static void bus_write_8(uint32_t, unsigned int);
static void bus_write_16(uint32_t, unsigned int);
static unsigned int peek_8(uint32_t);
unsigned int m68k_read_memory_8(unsigned int);
unsigned int m68k_read_memory_16(unsigned int);
unsigned int m68k_read_memory_32(unsigned int);
unsigned int m68k_read_immediate_16(unsigned int);
unsigned int m68k_read_immediate_32(unsigned int);
unsigned int m68k_read_pcrelative_8(unsigned int);
unsigned int m68k_read_pcrelative_16(unsigned int);
unsigned int m68k_read_pcrelative_32(unsigned int);
void m68k_write_memory_8(unsigned int, unsigned int);
void m68k_write_memory_16(unsigned int, unsigned int);
void m68k_write_memory_32(unsigned int, unsigned int);
unsigned int m68k_read_disassembler_8(unsigned int);
unsigned int m68k_read_disassembler_16(unsigned int);
unsigned int m68k_read_disassembler_32(unsigned int);
unsigned int cpu_dma_read_16(uint32_t);
void cpu_dma_write_16(uint32_t, unsigned int);
uint32_t cpu_pc(void);
uint32_t cpu_peek_32(uint32_t);
static void instruction_hook(unsigned int);
int cpu_trace_open(const char *);
void cpu_trace_close(void);

static unsigned char ram[SIM_RAM_MAX], ram_badpar[SIM_RAM_MAX];
static unsigned char rom[SIM_ROM_SIZE];
static uint32_t ram_top;
static uint64_t slice_base, waits;
static int in_slice, ram_enabled, invert_high, invert_low, parity_ff;
static int berr_pending;
static FILE *trace_file;
static uint32_t fetch_next, last_pc;
static uint32_t reported[16];
static int reported_count, high_reported;


/* Loads the two EPROM images into the ROM and makes the memory empty */
int
cpu_init(void)
{
  if (load_rom_half(sim_cfg.rom_even, 0) || load_rom_half(sim_cfg.rom_odd, 1))
    return(-1);

  if (sim_cfg.faults & FAULT_ROM_CRC)
    rom[0x7f00] ^= 0x01;

  ram_top = (uint32_t)sim_cfg.memory_kb * 1024;
  memset(ram, 0, sizeof(ram));
  memset(ram_badpar, 0, sizeof(ram_badpar));
  m68k_init();
  m68k_set_cpu_type(M68K_CPU_TYPE_68000);
  m68k_set_int_ack_callback(irq_acknowledge);
  m68k_set_instr_hook_callback(instruction_hook);

  return(0);
}


/* Reads one 16 KB EPROM: the even (0) or odd (1) bytes of the ROM */
static int
load_rom_half(const char *path, int odd)
{
  unsigned char half[SIM_ROM_SIZE / 2];
  FILE *f;
  size_t got;
  int i;


  f = fopen(path, "rb");

  if (f == NULL)
    {
      sim_message("cannot open the ROM image %s", path);
      return(-1);
    }

  got = fread(half, 1, sizeof(half), f);
  fclose(f);

  if (got != sizeof(half))
    {
      sim_message("%s: not a 16 KB EPROM image", path);
      return(-1);
    }

  for (i = 0; i < SIM_ROM_SIZE / 2; i++)
    rom[2 * i + odd] = half[i];

  return(0);
}


/* Power-up: the ROM is at address 0 again and the CPU is reset */
void
cpu_power_up(void)
{
  ram_enabled = 0;
  invert_high = 0;
  invert_low = 0;
  parity_ff = 0;
  berr_pending = 0;
  slice_base = 0;
  m68k_pulse_reset();
}


/* The current simulated time, in CPU cycles */
uint64_t
cpu_now(void)
{
  if (in_slice)
    return(slice_base + waits + m68k_cycles_run());
  return(slice_base);
}


/* Runs the CPU for about the given number of cycles; returns those used */
int
cpu_run_slice(int cycles)
{
  int used;


  if (berr_pending)
    {
      berr_pending = 0;
      cpu_bus_error();
    }

  waits = 0;
  in_slice = 1;
  used = m68k_execute(cycles);
  in_slice = 0;
  slice_base += waits + used;

  return(used + (int)waits);
}


/*
** Takes a bus error as a 68000 does: the supervisor state, a group 0
** frame (status word, access address, instruction register, SR, PC) and
** the vector at address 8.
*/
void
cpu_bus_error(void)
{
  unsigned int sr, pc, sp, usp, ir;


  sr = m68k_get_reg(NULL, M68K_REG_SR);
  pc = m68k_get_reg(NULL, M68K_REG_PC);
  ir = m68k_get_reg(NULL, M68K_REG_IR);

  if (!(sr & 0x2000))
    {
      usp = m68k_get_reg(NULL, M68K_REG_SP);
      sp = m68k_get_reg(NULL, M68K_REG_ISP);
      m68k_set_reg(M68K_REG_SR, (sr | 0x2000) & 0x7fff);
      m68k_set_reg(M68K_REG_USP, usp);
      m68k_set_reg(M68K_REG_SP, sp);
    }
  else
    m68k_set_reg(M68K_REG_SR, sr & 0x7fff);

  sp = m68k_get_reg(NULL, M68K_REG_SP);
  sp -= 4;
  m68k_write_memory_32(sp, pc);
  sp -= 2;
  m68k_write_memory_16(sp, sr);
  sp -= 2;
  m68k_write_memory_16(sp, ir);
  sp -= 4;
  m68k_write_memory_32(sp, pc);
  sp -= 2;
  m68k_write_memory_16(sp, 0x0016);
  m68k_set_reg(M68K_REG_SP, sp);
  m68k_set_reg(M68K_REG_PC, m68k_read_memory_32(8));
}


/* BERR is asserted: the bus error is taken before the next slice */
void
cpu_bus_error_request(void)
{
  berr_pending = 1;
  cpu_end_slice();
}


/* Ends the current slice early, so that an event is seen at once */
void
cpu_end_slice(void)
{
  if (in_slice)
    m68k_end_timeslice();
}


/* DUART3 OP2 (DRAM_ENA_L): RAM, not the ROM, at address 0 */
void
cpu_set_ram_enable(int enable)
{
  ram_enabled = enable;
}


/* DUART0 OP2 (high byte) or DUART2 OP2 (low byte): write bad parity */
void
cpu_set_parity_invert(int low_byte, int invert)
{
  if (low_byte)
    invert_low = invert;
  else
    invert_high = invert;
}


/* The level 7 acknowledge clears the parity error flip-flop */
void
cpu_parity_clear(void)
{
  parity_ff = 0;
  irq_set(IRQ_LEVEL_PARITY, IRQ_SRC_PARITY, 0);
}


int
cpu_parity_pending(void)
{
  return(parity_ff);
}


/* A byte with bad parity was read with checking on */
static void
parity_error(void)
{
  if (parity_ff)
    return;

  parity_ff = 1;
  sim_verbose("RAM parity error at PC %06x", cpu_pc());
  irq_set(IRQ_LEVEL_PARITY, IRQ_SRC_PARITY, 1);
  lance_reset();
  cpu_end_slice();
}


/*
** Reports an access that nothing on the board answers (the I/O page's
** last 32 bytes, where the 74F138's eighth output is not used), once per
** address.
*/
static void
undecoded(uint32_t addr, int write)
{
  int i;


  for (i = 0; i < reported_count; i++)
    if (reported[i] == (addr & ~1u))
      return;


  if (reported_count < 16)
    reported[reported_count++] = addr & ~1u;

  sim_message("undecoded %s at %06x (PC %06x, cycle %llu); the real board "
	      "would hang", write ? "write" : "read", addr, cpu_pc(),
	      (unsigned long long)cpu_now());
}


/*
** The board decodes A20-A0 only: the PAL looks at A20-A19, the ROM at
** A14-A1 (and A18 against the PROM), the PROM at A5-A1, the EEPROM at
** A11-A1, the I/O page at A7-A1.  So every region repeats, and A23-A21
** are ignored.  The system image relies on this: with autobaud set it
** writes through a null port pointer to 0xfffffc, which lands harmlessly
** in the ROM.  Such an access is noted (with -v) once.
*/
static uint32_t
decode(uint32_t addr)
{
  if ((addr & 0xe00000) && !high_reported)
    {
      high_reported = 1;
      sim_verbose("access at %06x (PC %06x) wraps to %06x", addr, cpu_pc(),
		  addr & 0x1fffff);
    }

  return(addr & 0x1fffff);
}


/* Reads the I/O page: the low byte of the word at an even address */
static unsigned int
io_read(uint32_t addr)
{
  unsigned int off, value;


  off = addr & 0xff;
  board_sync();

  if (off < 0x80)
    value = 0xff00 | duart_read((int)(off >> 5), (int)((off >> 1) & 15));
  else if (off < 0xa0)
    value = lance_read((int)((off >> 1) & 1));
  else if (off < 0xc0)
    value = 0xff00 | gatearray_read((int)(((off - 0xa0) >> 1) & 7));
  else if (off < 0xe0)
    value = 0xffff;
  else
    {
      undecoded(addr, 0);
      value = 0xffff;
    }

  irq_update();

  return(value);
}


/* Writes the I/O page: a word, or the byte of a byte-wide device */
static void
io_write(uint32_t addr, unsigned int value)
{
  unsigned int off;


  off = addr & 0xff;
  board_sync();

  if (off < 0x80)
    duart_write((int)(off >> 5), (int)((off >> 1) & 15), value & 0xff);
  else if (off < 0xa0)
    lance_write((int)((off >> 1) & 1), value & 0xffff);
  else if (off < 0xc0)
    gatearray_write((int)(((off - 0xa0) >> 1) & 7), value & 0xff);
  else if (off < 0xe0)
    latch_write(value & 0xff);
  else
    undecoded(addr, 1);

  irq_update();
}


static unsigned int
bus_read_8(uint32_t addr)
{
  unsigned int word;


  addr = decode(addr);

  if (addr < SIM_RAM_MAX)
    {
      if (!ram_enabled)
	return(rom[addr & (SIM_ROM_SIZE - 1)]);

      if (addr >= ram_top)
	return(0xff);

      if (ram_badpar[addr] && (latch_value() & LATCH_PARITY_ENA))
	parity_error();
      return(ram[addr]);
    }

  if (addr >= SIM_ROM_BASE && addr < 0x1c0000)
    return(rom[addr & (SIM_ROM_SIZE - 1)]);

  word = bus_read_16(addr & ~1u);

  if (addr & 1)
    return(word & 0xff);

  return(word >> 8);
}


static unsigned int
bus_read_16(uint32_t addr)
{
  unsigned int value;


  addr = decode(addr) & ~1u;

  if (addr < SIM_RAM_MAX)
    {
      if (!ram_enabled)
	return((unsigned int)rom[addr & (SIM_ROM_SIZE - 1)] << 8
		| rom[(addr + 1) & (SIM_ROM_SIZE - 1)]);

      if (addr >= ram_top)
	return(0xffff);

      if ((ram_badpar[addr] || ram_badpar[addr + 1])
	  && (latch_value() & LATCH_PARITY_ENA))
	parity_error();
      return((unsigned int)ram[addr] << 8 | ram[addr + 1]);
    }

  if (addr < 0x100000)
    return(0xff00 | eeprom_read((int)((addr & 0xfff) >> 1)));

  if (addr < SIM_ROM_BASE)
    return(io_read(addr));

  if (addr < 0x1c0000)
    {
      value = addr & (SIM_ROM_SIZE - 1);
      return((unsigned int)rom[value] << 8 | rom[value + 1]);
    }

  return(0xff00 | prom_read((int)((addr >> 1) & (SIM_PROM_SIZE - 1))));
}


static void
bus_write_8(uint32_t addr, unsigned int value)
{
  addr = decode(addr);
  value &= 0xff;

  if (addr < SIM_RAM_MAX)
    {
      if (!ram_enabled || addr >= ram_top)
	return;

      ram[addr] = (unsigned char)value;
      ram_badpar[addr] = (unsigned char)((addr & 1) ? invert_low
					 : invert_high);
      return;
    }

  if (addr < 0x100000)
    {
      if (addr & 1)
	eeprom_write((int)((addr & 0xfff) >> 1), value);
      return;
    }

  if (addr < SIM_ROM_BASE)
    {
      if ((addr & 0xe0) == 0x80)
	{
	  if (addr & 1)
	    io_write(addr & ~1u, value);
	  else
	    io_write(addr, value << 8 | value);
	}
      else if (addr & 1)
	io_write(addr & ~1u, value);
    }
}


static void
bus_write_16(uint32_t addr, unsigned int value)
{
  addr = decode(addr) & ~1u;
  value &= 0xffff;

  if (addr < SIM_RAM_MAX)
    {
      if (!ram_enabled || addr >= ram_top)
	return;

      ram[addr] = (unsigned char)(value >> 8);
      ram[addr + 1] = (unsigned char)value;
      ram_badpar[addr] = (unsigned char)invert_high;
      ram_badpar[addr + 1] = (unsigned char)invert_low;

      return;
    }

  if (addr < 0x100000)
    eeprom_write((int)((addr & 0xfff) >> 1), value & 0xff);
  else if (addr < SIM_ROM_BASE)
    io_write(addr, value);
}


/* Reads memory without side effects, for the disassembler */
static unsigned int
peek_8(uint32_t addr)
{
  addr &= 0x1fffff;

  if (addr < SIM_RAM_MAX)
    {
      if (!ram_enabled)
	return(rom[addr & (SIM_ROM_SIZE - 1)]);

      if (addr >= ram_top)
	return(0xff);
      return(ram[addr]);
    }

  if (addr >= SIM_ROM_BASE && addr < 0x1c0000)
    return(rom[addr & (SIM_ROM_SIZE - 1)]);

  return(0xff);
}


unsigned int
m68k_read_memory_8(unsigned int addr)
{
  waits += WAIT_STATES;
  return(bus_read_8(addr));
}


unsigned int
m68k_read_memory_16(unsigned int addr)
{
  waits += WAIT_STATES;
  return(bus_read_16(addr));
}


unsigned int
m68k_read_memory_32(unsigned int addr)
{
  unsigned int high;


  waits += 2 * WAIT_STATES;
  high = bus_read_16(addr);
  return(high << 16 | bus_read_16(addr + 2));
}


/* Instruction stream reads: the opcode and its extension words */
unsigned int
m68k_read_immediate_16(unsigned int addr)
{
  waits += WAIT_STATES;
  fetch_next = addr + 2;
  return(bus_read_16(addr));
}


unsigned int
m68k_read_immediate_32(unsigned int addr)
{
  unsigned int high;


  waits += 2 * WAIT_STATES;
  fetch_next = addr + 4;
  high = bus_read_16(addr);

  return(high << 16 | bus_read_16(addr + 2));
}


unsigned int
m68k_read_pcrelative_8(unsigned int addr)
{
  waits += WAIT_STATES;
  return(bus_read_8(addr));
}


unsigned int
m68k_read_pcrelative_16(unsigned int addr)
{
  waits += WAIT_STATES;
  return(bus_read_16(addr));
}


unsigned int
m68k_read_pcrelative_32(unsigned int addr)
{
  return(m68k_read_memory_32(addr));
}


void
m68k_write_memory_8(unsigned int addr, unsigned int value)
{
  waits += WAIT_STATES;
  bus_write_8(addr, value);
}


void
m68k_write_memory_16(unsigned int addr, unsigned int value)
{
  waits += WAIT_STATES;
  bus_write_16(addr, value);
}


void
m68k_write_memory_32(unsigned int addr, unsigned int value)
{
  waits += 2 * WAIT_STATES;
  bus_write_16(addr, value >> 16);
  bus_write_16(addr + 2, value & 0xffff);
}


unsigned int
m68k_read_disassembler_8(unsigned int addr)
{
  return(peek_8(addr));
}


unsigned int
m68k_read_disassembler_16(unsigned int addr)
{
  return(peek_8(addr) << 8 | peek_8(addr + 1));
}


unsigned int
m68k_read_disassembler_32(unsigned int addr)
{
  return(m68k_read_disassembler_16(addr) << 16
	  | m68k_read_disassembler_16(addr + 2));
}


/* The LANCE's DMA: RAM only, no parity check, absent banks float */
unsigned int
cpu_dma_read_16(uint32_t addr)
{
  addr &= 0xfffffe;

  if (addr >= ram_top)
    return(0xffff);
  return((unsigned int)ram[addr] << 8 | ram[addr + 1]);
}


void
cpu_dma_write_16(uint32_t addr, unsigned int value)
{
  addr &= 0xfffffe;

  if (addr >= ram_top)
    return;

  ram[addr] = (unsigned char)(value >> 8);
  ram[addr + 1] = (unsigned char)value;
  ram_badpar[addr] = 0;
  ram_badpar[addr + 1] = 0;
}


uint32_t
cpu_pc(void)
{
  return(m68k_get_reg(NULL, M68K_REG_PPC));
}


/* Reads a long from memory without side effects */
uint32_t
cpu_peek_32(uint32_t addr)
{
  return(m68k_read_disassembler_32(addr));
}


/*
** Called before each instruction: adds the bus cycles Musashi does not
** make (see the top of this file) to the previous instruction, and writes
** the instruction trace (the time, the PC and the instruction).  An
** instruction that read one word and did not end where its reads did
** changed the flow, or skipped a word as DBcc does.
*/
static void
instruction_hook(unsigned int pc)
{
  char text[128];
  uint64_t now;
  unsigned int opcode;


  if (pc != fetch_next && fetch_next - last_pc == 2)
    {
      waits += WAIT_STATES;
      opcode = m68k_read_disassembler_16(last_pc);

      if ((opcode & 0xfff8) == 0x51c8 && pc == last_pc + 4)
	waits += WAIT_STATES;
    }

  last_pc = pc;

  if (trace_file == NULL)
    return;

  now = cpu_now();

  if (now < sim_cfg.trace_from)
    return;

  m68k_disassemble(text, pc, M68K_CPU_TYPE_68000);
  fprintf(trace_file, "%12llu %06x  %s\n", (unsigned long long)now, pc, text);
}


int
cpu_trace_open(const char *path)
{
  trace_file = fopen(path, "w");

  if (trace_file == NULL)
    {
      sim_message("cannot create the trace file %s", path);
      return(-1);
    }

  return(0);
}


void
cpu_trace_close(void)
{
  if (trace_file == NULL)
    return;

  fclose(trace_file);
  trace_file = NULL;
}
