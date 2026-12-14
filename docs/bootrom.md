# The DECserver 200 boot ROM

The boot ROM is two 16 KB EPROMs, 273E5 (the even bytes) and 272E5 (the odd bytes), seen by the
68000 as one 32 KB ROM at 0x180000.  The same ROM serves the DECserver 200 and the DECrouter
200.  Its version, as it reports it in the 901 banner and in MOP SYSTEM ID, is BL18.  The last
long of the ROM, 0x28bf0d62 at 0x187ffc, is the CRC-32 of the rest (the zlib CRC with its halves
swapped), checked by self test 11.

The commented source is `src/bootrom.s`.  This document gives the overall structure; the MOP
load and dump are described in `docs/mop.md`, the hardware in `docs/hardware.md`.

## Layout

| Address           | Contents                                                              |
|-------------------|-----------------------------------------------------------------------|
| 0x180000-0x180023 | exception vectors used at reset (SSP 0x400, PC 0x180064)              |
| 0x180024-0x18011b | trap handlers for early faults, reset, the power-up path              |
| 0x18011c-0x1803f1 | the restart path, the self-test dispatcher, pass control, failure logging |
| 0x1803f2-0x1830f5 | the self tests and their helpers                                      |
| 0x1830f6-0x18352f | RAM march test, the interrupt handlers of the tests, bus error        |
| 0x1835be-0x183935 | self-test data, the self-test table, the NVRAM area table, the factory defaults |
| 0x183936-0x185731 | the boot program: initialization, MOP load and dump, bugcheck, heap and queues |
| 0x185732-0x1861bb | console set-up, the serial interrupt handlers, the console driver and formatter |
| 0x1861bc-0x186985 | the LANCE driver                                                      |
| 0x186986-0x187745 | the console debugger                                                  |
| 0x187746-0x187e0f | debugger formats and the console messages                             |
| 0x187e10-0x187ffb | unused (0xff)                                                         |
| 0x187ffc-0x187fff | the ROM CRC                                                           |

## Power-up and the self tests

At reset the CPU starts at 0x180064, which runs test 01 (the CPU registers) without a stack and
then continues at 0x180078, the power-up path: it notes in d7 whether the unit is in
manufacturing mode (DUART2 IP4 low), lights the self-test LED, samples DUART0 IP4, the reset switch,
for half a second (held down, it restores the NVRAM factory defaults), and runs the self-test dispatcher at
0x1801da.  A restart (after a dump, a BOOT message, a watchdog bus error) enters at 0x18011c
instead, which resets the DUART channels and stops the LANCE first.

The dispatcher walks the table at 0x18370a.  Each entry is a routine address with the test
number in the high byte; bit 7 of that byte marks a test that runs without a stack (it returns
through a5) and bit 6 one that runs from the copy of the ROM that test 10 makes in RAM at
0x2000 + (address - 0x180000).  A test returns d0 = 0 when it passes, or a failure code with
details in d1 and d2.  A failure goes to `selftest_failed` (0x180316), which writes the test
number, the code and the details to the NVRAM error log and stops with the LED off.  Some
failures (a port, the external Ethernet loopback, the modem signals) are only recorded as bits
in d6 outside manufacturing mode, and reported as messages later.

| No. | Test                                           | No. | Test                                     |
|-----|------------------------------------------------|-----|------------------------------------------|
| 01  | CPU registers                                  | 21  | LANCE internal loopback                  |
| 02  | RAM mapped at address 0                        | 22  | LANCE address filter                     |
| 03  | RAM data and address lines, fills, parity      | 23  | LANCE forced collisions                  |
| 04  | RAM march test (manufacturing mode only)       | 24  | LANCE promiscuous mode, CPU-appended CRC |
| 05  | spurious interrupts                            | 25  | LANCE promiscuous mode                   |
| 06  | DUART0 timer interrupt                         | 26  | LANCE CRC error detection                |
| 07  | LANCE registers                                | 27  | LANCE byte swap                          |
| 08  | watchdog and board reset                       | 28  | LANCE multicast filter                   |
| 09  | DUART1 timer interrupt                         | 29  | Ethernet external loopback (transceiver) |
| 10  | copy the ROM to RAM                            | 30  | serial character formats                 |
| 11  | ROM CRC                                        | 31  | serial break                             |
| 12  | Ethernet address PROM                          | 32  | serial framing (external loopback only)  |
| 13  | RAM parity detection                           | 33  | serial overrun                           |
| 14  | NVRAM write and write protection               | 34  | serial baud rates                        |
| 15  | NVRAM factory defaults (when needed)           | 38  | system exerciser: LANCE, ports, timer together |
| 16  | NVRAM checksums                                |     |                                          |
| 17  | modem signals (/MC model only)                 |     |                                          |
| 18  | RTS/CTS                                        |     |                                          |

The test numbers are written as hexadecimal values that read as decimal numbers; tests 21-38
run from the RAM copy.  The notes in `src/bootrom.s` give each test's failure codes.

In manufacturing mode, or when the parameter block asks for it, the dispatcher repeats the
tests; otherwise it stores the results in the parameter block and goes on to the boot program.

## The parameter block

The ROM keeps a 256-byte parameter block 0x100 bytes below the top of RAM (0x3ff00, 0x5ff00 or
0x7ff00); its address is kept in RAM at 0x558.  It survives restarts, and it is how the ROM and
the system image talk to each other:

| Offset      | Contents                                                          |
|-------------|-------------------------------------------------------------------|
| 0x00-0x1f   | debugger breakpoint addresses                                     |
| 0x24        | the instructions under the breakpoints                            |
| 0x36        | debugger and bugcheck flags (bit 7: a bugcheck is in progress)    |
| 0x3c, 0x3e  | self-test repeat count and flags (repeat, external loopback, ...) |
| 0x48        | flags: bit 0 a bugcheck happened, bit 6 dump done, bit 7 load from the host at 0x68 |
| 0x4a        | the self-test results (d6)                                        |
| 0x4e        | the NVRAM bad-block mask                                          |
| 0x58-0x67   | the bugcheck record: PC, SP, SR, value, code                     |
| 0x68        | the load host's address                                           |
| 0x6e        | the dump host's address                                           |
| 0x74        | the marker "dump"                                                  |
| 0x80        | entry points of the ROM for the system image: debugger, bugcheck, restart |
| 0x9e        | the addresses of the factory default blocks in the ROM            |
| 0xb0-0xe9   | the parameters of the PARAMETER LOAD message                      |
| 0xea        | the ROM version, "BL18"                                            |
| 0xf2        | the SYSTEM ID interval                                             |
| 0xfa        | the retry count after a failed external loopback                  |
| 0xff        | checksum of bytes 0x00-0xfe                                       |

Below the block the ROM keeps its stack (the block address - 0x1f00), its heap (from - 0x1e40)
and its receive buffers (from - 0x4400).

## The boot program

`boot_main` (0x183936) sets up exception stubs, timers, the heap and the console
(`init_boot_ram`, 0x183b4e), prints the banner and the self-test messages, and runs the MOP load
(`mop_load_start`, 0x183f70; the main loop is `boot_wait_loop`, 0x183fde).  When the load
completes, `start_image` (0x1841b2) jumps to the transfer address.  After a bugcheck the dump is
run by `mop_dump_main` (0x184c6c).  See `docs/mop.md`.

Bugcheck codes of the ROM (`bugcheck`, 0x1853ea, message 913):

| Code          | Cause                                   |
|---------------|-----------------------------------------|
| 2-11          | the exception of that vector number     |
| 12            | any other vector from 13 to 126         |
| 13            | spurious interrupt                      |
| 0x11          | LANCE memory error (MERR)               |
| 0x12          | LANCE initialization timeout            |
| 0x14          | LANCE buffer error (BUFF)               |
| 0x15          | heap exhausted                          |
| 0x21          | boot stack error                        |
| 0x22          | queue element missing                   |
| 0x23          | bad heap free                           |
| 0x24          | no transmit descriptor                  |
| 0x31, 0x32    | console driver: bad terminator, bad state |
| 0x100         | vector 127                              |
| 0x400         | bus error with the "dump" marker set    |

## The console

The console is the port named by server parameter byte 0x58 (default 1), at the speed and format
of that port's NVRAM block (default 9600 baud, 8 bits, no parity).  The console driver
(0x185de0-0x186150) does line input with DEL, CTRL/U and CTRL/R editing and XON/XOFF output
control; CTRL/P after a failed load restarts the boot.

Messages are printed by `console_printf` (0x185e42), whose format directives are a percent
sign, an optional count n of one or two digits (1 if omitted), and a letter:

| Directive | Output                                         |
|-----------|------------------------------------------------|
| %nA       | n NUL-terminated strings                       |
| %nL       | n counted strings                              |
| %nH       | the argument in n hexadecimal digits           |
| %nD       | the argument in n decimal digits, space-filled |
| %nB       | the low n bits of the argument in binary       |
| %nN       | n carriage return/line feed pairs              |
| %nS       | n spaces                                       |

Messages, from 0x187866: 901 Initializing; 902 Waiting for image load; 903 Loading from host;
904 Image load complete; 905 Waiting for image dump; 906 Dumping to host; 907 Image dump
complete; 908 Resetting console terminal; 912 Load failure, timeout; 913 Fatal Bugcheck; 914
Dump failure, timeout; 915 Transmission failure after ten attempts; 916 Invalid image file, load
aborted; 920-925 port parameter, hardware and modem signal errors; 930-936 server parameter,
hardware revision and service checksum errors; 941-944 transceiver loopback and heartbeat
errors; 950 Troubleshooting procedures should be followed; 951 will retry operation in N
minutes.

## The console debugger

A small debugger (0x186986) is entered after "904 Image load complete", just before the image is
started, and after "913 Fatal Bugcheck", but only if bit 1 of server parameter byte 0x59 is set
in NVRAM (it is clear in the factory defaults).  It saves the registers, takes over the trace,
TRAP #0 and serial vectors, and prompts with "*".  Its commands, with numbers in hexadecimal:

| Command            | Action                                                   |
|--------------------|----------------------------------------------------------|
| `bN addr`          | set breakpoint N (0-7)                                   |
| `bcN`, `bc`        | clear breakpoint N, clear all                            |
| `d start end`      | dump memory as words, eight per line, with ASCII; CTRL/C stops it |
| `e addr`           | open a word; `eb addr` a byte; `e@ addr` a long through the pointer at addr |
| `g [addr]`         | go, at addr or at the saved PC                           |
| `r`                | print the registers                                      |
| `$aN`, `$dN`, `$s` | open address register N, data register N, the SR       |
| `$b`               | list the breakpoints                                     |
| `s`, `n`           | single step on, off                                      |
| `*`                | open the next location                                   |
| `-`                | close the open location                                  |

On an open location, typing a value deposits it; carriage return closes the location, line feed
opens the next one, and escape (in long mode) follows the pointer.  Errors are shown as ">>CE"
(a command error) and ">>RE" (a bad digit, number or address).  Breakpoints are TRAP #0
instructions; "g" resumes with the trace bit set so that the breakpoint under the PC can be put
back after one instruction.
