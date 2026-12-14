# DECserver 200 hardware

This describes the hardware of the DECserver 200 (and the DECrouter 200, built on the same main
board) as the firmware uses it.  It was first reconstructed from the boot ROM and the system
image, then checked against the engineering drawings, MP01827 "DECserver 200 Engineering
Drawings" (October 1987), and the earlier set MP01828, "DSRVC-A" (the DECrouter 200, July 1986),
both widely available online as scanned PDFs.  References such as "CPU6 p48" are the sheet of the main board drawing
set 5418034 and the page of MP01827.  What neither the drawings nor the
code establishes is marked "(inferred)".

## Boards and build variants

The main board (5418034) holds the CPU, memory, DUARTs, Ethernet controller and modem logic; an
RS232 I/O board (5418027, pages 19-29) carries the eight DB25 connectors with the data line
drivers and receivers and the four front panel LEDs.  The component configuration table on INT4
(p64) lists the build variants:

| Jumper or parts            | Variant                                                            |
|----------------------------|--------------------------------------------------------------------|
| W4 in / out                | DECrouter 200 (DSRVC-AA/AB) / DECserver 200 (DSRVB-xx)             |
| modem parts fitted, W3 out | RS-232 with modem control, DSRVB-AA/AB (the "/MC" units)           |
| modem parts omitted, W3 in | DEC423, DSRVB-BA/BB: no DC7053B, no modem drivers or receivers     |
| W1, W2 and banks 2-3       | RAM size: 256 KB (W1, W2 out), 384 KB (W2 in), 512 KB (W1 in)      |
| W7 / R21                   | 27256 EPROMs (32K × 8) / 27128 EPROMs (16K × 8)                    |
| E96, R82 / W18-W21, W23    | with / without the LANCE hardware workaround chip (DC7052)         |
| W24                        | the Am7992 SIA's TSEL pin: in = "full step", out = "half step"; never fitted |

On a DEC423 build, jumpers W10-W17 and W22 route some of the unused modem connector lines to the
CTS inputs and to DUART2 IP5 (TRM2 p68).

The parts lists give three main board variants (inferred from their notes): 54-18034-01, RS-232
with modem control and 384 KB; -02, DEC423 and 384 KB; -03, the DECrouter, RS-232 and 512 KB.
The DECrouter 200 uses the same main board and the same RS232 I/O board as the DECserver.

## Board revisions

MP01828 (July 1986) shows the main board at revision A; MP01827 (October 1987) has three sheets
at revision B and two later changes:

- **CPU5**: on revision A the CPU clock (from the SIA's transmit clock) and the 29.4912 MHz
  oscillator reach their drivers through the two-pin headers J6 and J1, which a factory tester
  (FF333) used to supply its own clocks; shorting plugs were inserted after the test.  Revision B
  replaces them with wires (ECO 5418034-LK001).
- **CPU7**: the pull-up of the power-up clear, R3, changes from 5.1K to 2K.
- **MEM2**: only a duplicated designator is corrected.
- ECO LK001 also moves the timing parts of the watchdog one-shot onto its leads.
- ECO 5418034-MK002 (October 1987, "rev B2 new build") removes the LANCE workaround chip E96
  (DEC DC7052, 21-25710-02, "GATE ARRAY, LANCE") and R82, and fits the bypass jumpers W18-W21 and
  W23 instead.  The later parts list also has a newer LANCE (21-21672-07 instead of -04), which
  is probably why the workaround was no longer needed.

The revision A parts list gives the boot ROMs as 23-225E5 (E31) and 23-226E5 (E17); the later list
has 23-273E5 for E31, so the 273E5/272E5 pair of this project is a later ROM than the one first
fitted.

## Memory map

From the address table printed on CPU6 (p48):

| Address             | Device                                                              |
|---------------------|---------------------------------------------------------------------|
| 0x000000-0x07ffff   | RAM, four 128 KB banks (0x00000, 0x20000, 0x40000, 0x60000)         |
| 0x080001-0x080fff   | EEPROM (the "NVRAM"): a 2816A, 2K × 8, one byte on each odd address |
| 0x100001-0x10007f   | four DUARTs, 0x20 bytes apart, registers on odd addresses           |
| 0x100080, 0x100082  | Am7990 LANCE: register data port (RDP), register address port (RAP) |
| 0x1000a1-0x1000ab   | "gate array": the DC7053B modem control chip                        |
| 0x1000c1            | "config latch": a 74LS273, write only                               |
| 0x180000-0x187fff   | EPROM: two 27128, E31 (273E5, even bytes) and E17 (272E5, odd bytes) |
| 0x1c0001-0x1c003f   | Ethernet address PROM: an 82S123, 32 × 8, on odd addresses          |

A 16R4 PAL (E30) decodes A20-A19 into RAM, EEPROM, I/O and ROM, and makes DTACK; a 74F138 (E24)
on A7-A5 selects within the I/O page: DUART 0-3, the LANCE, the modem gate array and the config
latch.  The 68000's VPA is tied inactive, so every interrupt is vectored by the board.

**RAM.**  Each bank is four 64K × 4 DRAMs (MEM6-7 p56-57): bank 0 E75, E86, E99, E107; bank 1
E76, E87, E100, E108; bank 2 E77, E88, E101, E109; bank 3 E78, E89, E102, E110.  RAS and CAS go
to every bank, and A18-A17 select the bank through its output and write enables.  The row address
is A1-A8 (plus A17 for the parity chips).  Units have 256, 384 or 512 KB; the firmware reads the
size from DUART1 IP6 (W1) and DUART2 IP6 (W2).

**ROM overlay.**  After a reset, RAM_ENA_L is inactive and the decode PAL puts the ROM at address
0 as well, so the 68000 fetches its reset vectors from it.  DUART3 OP2 (DRAM_ENA_L) enables the
RAM there (self test 02).

**DRAM refresh is done by software.**  The board has no refresh circuit.  The DUART0
counter/timer interrupts through vector 0x77 (REFRESH_TIM on the INT4 table) about every 3.8 ms,
and the handler reads 256 consecutive words (in the boot ROM, 0x1832b4) or executes 256
consecutive instruction words from RAM, mostly NOPs (in the system image, 0x4bfe), which strobes
all 256 rows.  Code that runs with that interrupt masked for long refreshes the DRAM itself by
reading the first 0x200 bytes of RAM.

**Parity.**  Two 256K × 1 DRAMs (E64 for the high byte, E65 for the low byte) hold a parity bit
per byte, generated and checked by 74F280s (MEM4-5 p54-55).  Checking is enabled by config latch
bit 6 (PAR_DIS_L).  An error sets a flip-flop whose PARITY_ERR_L interrupts at level 7 (vector
0x7f), and also resets the LANCE; the flip-flop is cleared by the level 7 interrupt acknowledge.
For the self test, DUART0 OP2 (SET_HBT_PAR_L) and DUART2 OP2 (SET_LBT_PAR_L) invert the parity bit
written for the high and the low byte.

**EEPROM writes.**  A 2816A must not be written by accident, so a toggle flip-flop (E2 on MEM8
p58) guards it: the rising edge of EEPROM_WRT_H (DUART1 OP2; the firmware sets and then resets the
output bit) arms it, which lets exactly one write through and then disarms it.  Its state,
WRT_ENA_L, is DUART0 IP5: low while a write is armed.  The firmware writes one byte per 10 ms
clock tick, which gives the EEPROM its write time.

## Clocks

From CPU5 (p47): a 29.4912 MHz oscillator divided by a 74F161 gives DUART_CLK_H, 3.6864 MHz (the
DUART crystal input, so the standard baud rate tables apply) and TIMER_CLK_H, 1.8432 MHz.  The
68000 runs at 10 MHz, from the Ethernet interface's transmit clock.

## DUARTs

Four 2681-type DUARTs (MC68681 compatible), E22, E21, E20 and E19, at 0x100001 + 0x20 × n.
Register r of DUART n is at 0x100001 + 0x20 × n + 2 × r.  Each channel is a serial port: port p
(1-8) is on connector J(p), DUART (p-1)/2, channel A for odd p; its command register is at
0x100005 + 0x10 × (p-1).

Every DUART's IP0 and IP1 are the CTS inputs of its two channels, OP0 and OP1 their RTS outputs,
and OP4-OP7 the receive and transmit interrupt requests of channels A and B (OPCR 0xf4 or 0x34).
IP3 is not connected.  The DUARTs' own interrupt outputs are combined into the CTS change
interrupt.  The other pins (TRM6-7 p72-73):

| Pin  | DUART 0 (0x100001)        | DUART 1 (0x100021)        | DUART 2 (0x100041)        | DUART 3 (0x100061)  |
|------|---------------------------|---------------------------|---------------------------|---------------------|
| IP2  | TIMER_CLK_H, 1.8432 MHz   | TIMER_CLK_H, 1.8432 MHz   | REFRESH_TIM_L (DUART0 OP3) | REFRESH_TIM_L      |
| IP4  | RESET_SW_L: the reset switch (J3) | SERVER_ROUTER: W4, high = server | MFG_MODE_L: manufacturing mode (J2) | not connected |
| IP5  | WRT_ENA_L: EEPROM write armed | RS232_DEC423: W3, high = RS-232 | LOG_PRES_L (DEC423 builds, via W22) | not connected |
| IP6  | WARM_START_L: the watchdog flip-flop | 256KB_512KB: W1, low = 512 KB | 384K_H: W2, low = 384 KB | not connected |
| OP2  | SET_HBT_PAR_L: force bad parity, high byte | EEPROM_WRT_H: arm an EEPROM write | SET_LBT_PAR_L: force bad parity, low byte | DRAM_ENA_L: RAM at address 0 |
| OP3  | REFRESH_TIM_L: the refresh timer | GENERAL_TIM_L: the 100 Hz tick | WATCH_DOG_L: the watchdog | LED_H: the self-test LED |

The firmware's interpretations agree with all of these.  Holding the reset switch at power-up
restores the NVRAM factory defaults.  The counter/timers run in timer mode; each interrupt
handler restarts its timer, so (inferred) an interrupt comes every preset count: the DUART1
preset 0x47e0 gives about 100 Hz, the DUART0 preset 0x1b50 about 263 Hz.  DUART2's timer counts
the DUART0 timer output, so the watchdog period follows from both presets.

Speeds use baud rate generator set 2 (ACR bit 7): CSR codes 0 75, 1 110, 2 134.5, 3 150, 4 300,
5 600, 6 1200, 7 2000, 8 2400, 9 4800, 0xa 1800, 0xb 9600, 0xc 19200.  The factory default is
9600 baud, 8 bits, no parity, 1 stop bit.

## Interrupts

The vectors are produced in TTL by 74LS148 priority encoders and a 74LS244 vector driver (INT2-4,
p62-64), not by the DUARTs: the vector is 0x40 + 8 × level + source.  The table printed on INT4:

| Vector    | Address     | Source (drawing name)                     | Level |
|-----------|-------------|-------------------------------------------|-------|
| 0x48-0x4f | 0x120-0x13c | TXINT0-7: serial transmit, ports 1-8       | 1     |
| 0x57      | 0x15c       | GENERAL_TIM: DUART1 timer, the system tick | 2     |
| 0x5f      | 0x17c       | LANCE_INT                                  | 3     |
| 0x60      | 0x180       | DSR_PROC_INT: DSR change                   | 4     |
| 0x61      | 0x184       | CD_PROC_INT: carrier detect change         | 4     |
| 0x62      | 0x188       | RI_PROC_INT: ring indicator change         | 4     |
| 0x63      | 0x18c       | CTS_PROC_INT: CTS change (DUART input ports) | 4   |
| 0x64      | 0x190       | SMI_PROC_INT: speed mode indicate change   | 4     |
| 0x68-0x6f | 0x1a0-0x1bc | RXINT0-7: serial receive, ports 1-8        | 5     |
| 0x77      | 0x1dc       | REFRESH_TIM: DUART0 timer, DRAM refresh    | 6     |
| 0x7f      | 0x1fc       | PARITY_ERR: RAM parity error               | 7     |

Within a level the highest-numbered source wins (port 8 before port 1; SMI, CTS, RI, CD, DSR).

## The config latch (0x1000c1)

A 74LS273 (E69, TRM8 p74), cleared by WARM_CLR_L; the boot ROM keeps a copy in the low byte of d7.

| Bit | Signal            | Function                                                       |
|-----|-------------------|----------------------------------------------------------------|
| 0   | LED_SEL0_H        | front panel LED selection (with bit 1)                         |
| 1   | LED_SEL1_H        | front panel LED selection (with bit 0)                         |
| 2   | RESET_DIS_H       | 1 = the watchdog does not reset the board                      |
| 3   | WARM_STRT_CLR_H   | a rising edge re-arms the watchdog flip-flop                   |
| 4   | (TST_MOD_H, inverted) | 0 = test mode: CTS reads RTS, and the modem gate array is in its test mode; 1 = normal |
| 5   | SET_LED_H         | lights the network (carrier) LED, which a receive one-shot also lights |
| 6   | PAR_DIS_L         | 1 = RAM parity checking enabled                                |
| 7   | (DUART_CLR_H, inverted) | its data input is tied high: the first write to the latch releases the DUARTs from reset |

Bits 1-0 select what the DIAG and SOFT LEDs show through a 74LS153 (E15, TRM10), read from the
clearer scan of MP01828:

| Bits 1-0       | DIAG                 | SOFT                 |
|----------------|----------------------|----------------------|
| 00 (at reset)  | follows LED_H        | off                  |
| 01             | follows LED_H        | follows LED_H        |
| 10             | on                   | follows LED_H        |
| 11             | follows LED_H        | on                   |

"Follows LED_H" means lit while DUART3 OP3 is low, that is, while bit 3 of its output port
register is set; the DUART3 timer can drive OP3 to make the LED blink.  The system image writes
0x51 after a clean self test (both LEDs follow LED_H) and 0x53 after a failure (SOFT on), both
with test mode off and parity on.  The four LEDs (power, DIAG, SOFT and the network LED) are in one pack on the
I/O board; the power LED signal also holds the 68000 in reset and halt until the supply is good
(CPU2 p44, CPU7 p49).

## The watchdog

From CPU8 (p50): DUART2's timer output, WATCH_DOG_L, clears a flip-flop (E2, 74LS74) whose output
WARM_START_L is read on DUART0 IP6; config latch bit 3 sets it again.  Unless latch bit 2 is set,
the flip-flop tripping fires a 1.3 µs one-shot that makes WARM_CLR: it clears the config latch
(and so resets the DUARTs), resets the LANCE and the modem gate array, and asserts the 68000's
BERR.  So a watchdog timeout appears to the CPU as a bus error, not a reset.  The boot ROM's bus
error handler (0x18352a) checks for the marker "vect" at address 8 and then resumes through the
address stored at 4, which self test 08 uses; it also recognizes "pup " and "dump".

## Modem control

The DC7053B gate array (E72, TRM11 p77) holds the modem lines of the RS-232 builds.  Each
register has one bit per port: bit p-1 is port p.

| Address  | Direction | Signal                                       | DB25 pin |
|----------|-----------|----------------------------------------------|----------|
| 0x1000a1 | out       | DTR                                          | 20       |
| 0x1000a3 | out       | DSRS, data signaling rate select             | 23       |
| 0x1000a5 | in        | DSR                                          | 6        |
| 0x1000a7 | in        | CD (carrier detect)                          | 8        |
| 0x1000a9 | in        | RI (ring indicator)                          | 22       |
| 0x1000ab | in        | SMI, speed mode indicate                     | 12       |

Each input has its own change interrupt (vectors 0x60-0x64).  The chip's internal register map is
not drawn; the assignment above is the firmware's, and it fits the pins.  According to the
firmware, each input register is cleared by reading it twice, and in test mode DTR loops back to
DSR and CD and DSRS to SMI and RI (inferred).  The line drivers are NE5170s and the receivers
NE5180s.

The DB25 connectors (ESD2 p24) are wired alike: 2 TXD, 3 RXD, 4 RTS, 5 CTS, 6 DSR, 7 ground,
8 CD, 12 SMI, 20 DTR, 22 RI, 23 DSRS.

## LANCE

The Am7990 (E95, NET2 p79) shares the data bus and reaches the RAM by DMA through a BR/BG/BGACK
arbiter (ARB1 p65); its address lines A21-A23 are not connected.  Its serial interface is an
Am7992 SIA (E115, NET5 p82) with a 20 MHz crystal, isolation transformers and a 16-pin AUI header
J8 (pin 2/3 collision -/+, 4/5 transmit -/+, 8/9 receive -/+, 10 +12 V through a self-resetting
PTC fuse, 11 +12 V return, 6, 7, 12 and 15 ground), cabled to the transceiver connector.  On early
boards the SIA's outputs reach the LANCE through the DEC DC7052 "LANCE workaround" chip (E96,
NET4 p81); later builds bypass it with jumpers (see "Board revisions").  The LANCE is reset by WARM_CLR and by a RAM parity error.  The firmware sets CSR3 =
BSWP, so the station address in its init block is the PROM address with each pair of bytes
swapped.

## Ethernet address PROM

32 bytes in DEC's standard format: the six address bytes, a two-byte checksum (the three address
words added with end-around carry, rotating left one bit before each addition), the same eight
bytes in reverse order, and the test pattern FF 00 55 AA FF 00 55 AA twice.  Self test 12 checks
it.

## NVRAM layout

The offsets below are EEPROM byte numbers; byte n is at address 0x80001 + 2n.  Each block ends
with an additive checksum byte.

| Byte offset | Blocks × length | Contents                                       |
|-------------|-----------------|------------------------------------------------|
| 0x000       | 1 × 0xa5        | server parameters                              |
| 0x0a5       | 1 × 0x14        | error log (the last self-test failure) and hardware revision |
| 0x0bc       | 8 × 0x8c        | port parameters, ports 1-8                     |
| 0x51c       | 10 × 0x46       | service characteristics                        |
| 0x7d8       | 1 × 0x20        | not yet identified                             |

The server, port and service block layouts are in `docs/system-image.md`.
