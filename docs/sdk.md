# Writing programs for the DECserver 200

A DECserver 200 can run programs of our own, written in C and loaded over the Ethernet by its boot
ROM in place of PR0801ENG.SYS.  `src/sdk/` holds the starting materials: hardware definitions, the
startup code, a linker script, a small board support library, and an example.  None of this has
yet been run on a DECserver 200; it is built from what the disassembly and the drawings show (see
`docs/bootrom.md`, `docs/mop.md` and `docs/hardware.md`).

## Why it is practical

- The boot ROM loads any image the load host sends: it checks only that the load and transfer
  addresses are even and at least 0x400, and it does not look at the image header or any
  checksum (`docs/mop.md`).
- The 68000 is well served by GCC; the cross compiler here (`m68k-elf-gcc` 10.2) generates 68000
  code, and its `libgcc` (32-bit multiplication and division) is built for the 68000.
- The hardware is simple and now documented: four MC68681 DUARTs, an Am7990 LANCE, a 2816A EEPROM,
  a write-only config latch and a modem gate array.
- `mksys` (`src/tools/mksys.c`) makes the image header of PR0801ENG.SYS; given PR0801ENG.SYS's
  own contents it reproduces the original file byte for byte, so a load host that serves
  PR0801ENG.SYS serves our images the same way.

## What a program must do

The boot ROM starts the program at its transfer address in supervisor mode, at interrupt level 0,
on the ROM's stack, with the ROM's interrupt handlers still installed and running.  The startup
code `src/sdk/crt0.S` handles this:

1. **Load above 0x1400.**  The ROM's variables, which its interrupt handlers keep updating, are at
   0x400-0x72f.  Programs are linked at 0x1600 with the 512-byte header at 0x1400, like
   PR0801ENG.SYS.
2. **Take over the vectors at once**, with interrupts masked.  Every vector gets a stub that
   reports the exception; the timers and modem interrupts get real handlers.
3. **Keep the DRAM refreshed.**  The board has no refresh hardware.  The DUART0 counter/timer
   interrupts at level 6 (vector 0x77) about every 3.8 ms, and the handler reads 256 consecutive
   words, which strobes every DRAM row.  A program must never keep interrupt level 6 masked for
   more than a millisecond or two.
4. **Deal with the watchdog.**  DUART2's timer drives a watchdog that, unless config latch bit 2
   is set, resets the peripherals and raises a bus error.  `ds200_init()` sets bit 2 and stops
   the DUART2 timer output.
5. **Keep RAM at address 0**: DUART3 output OP2 must stay set, or the ROM reappears at 0.
6. **Quiet the interrupt requests**: the DUARTs' OP4-OP7 pins request the serial interrupts;
   `ds200_init()` makes them plain outputs held inactive, so the ports are polled.
7. **Leave the top of RAM alone**: the ROM's parameter block and buffers are there; the stack ends
   at 0x3b000, below them even with 256 KB of RAM, so that the ROM can still restart and dump.

## Files

| File                               | Contents                                                     |
|------------------------------------|--------------------------------------------------------------|
| `src/sdk/include/ds200/hw.h`       | addresses, registers and bits of the hardware                |
| `src/sdk/include/ds200/param.h`    | the ROM's parameter block and the NVRAM layout               |
| `src/sdk/include/ds200/ds200.h`    | the board support library                                    |
| `src/sdk/crt0.S`                   | the startup code, the refresh and tick handlers, the exception stubs |
| `src/sdk/ds200.ld`                 | the linker script                                            |
| `src/sdk/board.c`                  | board set-up, the config latch, LEDs, time, NVRAM, restart   |
| `src/sdk/console.c`                | polled serial ports, console output, `ds200_printf()`        |
| `src/sdk/ethernet.c`               | Ethernet through the LANCE, polled                           |
| `src/sdk/memory.c`                 | `memcpy()`, `memmove()`, `memset()`, `memcmp()`              |
| `src/examples/hello/hello.c`       | an example                                                   |
| `src/examples/netmon/netmon.c`     | an example of the Ethernet library: a network monitor        |
| `src/examples/template/`           | a starting point for your own program, with its own Makefile |
| `src/tools/mksys.c`                | `build/mksys`, which makes a load image from a linked program |

`make` builds `build/HELLO.SYS` and `build/NETMON.SYS` along with the firmware images.

## Starting your own program

`src/examples/template/` is a program directory meant to be copied out of the project and used as
the base of your own: `main.c` (a copy of `hello.c`), a `Makefile` that links the program with the
board support library and makes the load image with `mksys`, and a `README.md`.  Set `NAME` and
`SOURCES` in the `Makefile` and type `make`; `make run` runs the program in the simulator (see the
template's `README.md` and "Running your own programs" in `docs/simulator.md`).

The `Makefile` takes the SDK from `DS200`, which is either the project tree or an installed SDK.
`make install` installs one in `/usr/local/ds200sim` (`PREFIX/ds200sim`; see `docs/simulator.md`):
the headers in `include/ds200/`, `libds200.a`, `crt0.o` and `ds200.ld` in `lib/`, `mksys` in `bin/`,
the examples' sources in `examples/`, and their images, with the firmware's, in `images/`.  The
template installed there, `examples/template/`, has `DS200` and the simulator's path set to the
installation, so a copy of it builds and runs programs without the project tree.  With the
project tree instead, the template compiles the library from `src/sdk/` into its own `build/`
directory and builds `build/mksys` in the tree if needed; set `DS200` to the tree's path.

## The library

- `ds200_init()` (called by the startup code), `ds200_restart()` (restarts the unit through the
  ROM, which runs its self tests and loads again), `ds200_halt()`.
- `ds200_ram_size()`, `ds200_param_block()`, `ds200_is_router()`, `ds200_has_modem_control()`.
- The config latch through a shadow copy: `ds200_latch_write()`, `_set()`, `_clear()`, `_get()`;
  the LEDs: `ds200_led()` (the self-test LED signal), `ds200_network_led()`.
- `ds200_ipl()` and `ds200_ipl_restore()` set and restore the interrupt level.
- `ds200_ticks` counts the 100 Hz tick; `ds200_delay_ticks()`.
- Serial ports, polled: `ds200_port_init()`, `ds200_port_ready()`, `ds200_port_getc()`,
  `ds200_port_putc()`; the console (`ds200_console_port`, port 1 by default):
  `ds200_putc()`, `ds200_puts()`, `ds200_getc()`, `ds200_kbhit()`, `ds200_printf()` (`%c %s %d
  %u %x %X %%`, with the `-` flag for strings, the `0` flag, a field width and `l`).
- `ds200_nvram_read()` and `ds200_nvram_write()` (which arms each write, as the hardware
  requires), `ds200_ethernet_address()`.
- `ds200_set_vector()` installs an exception or interrupt handler.
- Ethernet: see below.
- `memcpy()`, `memmove()`, `memset()` and `memcmp()`, which GCC may call even in freestanding
  code.  There is no other C library; GCC's own headers (`<stddef.h>`, `<stdarg.h>`,
  `<stdint.h>`) can be used.

## Ethernet

`src/sdk/ethernet.c` drives the Am7990 LANCE.  Frames are passed whole, from the destination
address to the end of the data (14 to 1514 bytes), without the FCS, which the LANCE adds when it
sends and checks when it receives.

| Function | Use |
|----------|-----|
| `ds200_eth_init(address, flags)` | starts the Ethernet with the station address `address`, or the one in the address PROM if `NULL`; `flags` are `DS200_ETH_PROMISCUOUS` (receive every frame) and `DS200_ETH_ALL_MULTICAST` (every multicast frame).  Returns 0, or -1 if the LANCE did not initialize |
| `ds200_eth_stop()` | stops the LANCE |
| `ds200_eth_set_mode(flags)` | changes the flags |
| `ds200_eth_address(address)` | the station address in use |
| `ds200_eth_add_multicast(address)`, `ds200_eth_remove_multicast(address)` | the multicast addresses to receive, up to 16; broadcasts are always received |
| `ds200_eth_send(frame, length)` | queues a frame to send; returns 0, or -1 |
| `ds200_eth_peek(&frame)` | the next received frame, in place: returns its length and points `frame` at it, or returns 0 |
| `ds200_eth_release()` | gives that frame's buffer back to the LANCE |
| `ds200_eth_receive(buffer, size)` | copies the next received frame and releases it; returns its length, or 0 |
| `ds200_eth_poll()` | handles the LANCE's events; returns nonzero if a frame is waiting |
| `ds200_eth_header(frame, destination, type)` | fills in a header: destination, the station address, type |
| `ds200_eth_type(frame)` | a frame's type field |
| `ds200_eth_statistics()`, `ds200_eth_clear_statistics()` | the counters (`struct ds200_eth_statistics` in `ds200.h`) |

A program that answers one protocol looks like this:

    unsigned char frame[DS200_ETH_MAX_LENGTH];
    const unsigned char *rx;
    int length;

    ds200_eth_init(NULL, 0);
    ds200_eth_add_multicast(my_multicast);

    while (1)
      {
        length = ds200_eth_peek(&rx);

        if (length > 0)
          {
            if (ds200_eth_type(rx) == MY_TYPE)
              {
                ds200_eth_header(frame, rx + 6, MY_TYPE);  /* back to the sender */
                ... build the reply in frame + 14 ...
                ds200_eth_send(frame, reply_length);
              }

            ds200_eth_release();
          }

        ... other work ...
      }

How it works, and what a program should know:

- **Polled.**  The LANCE's interrupt is not used.  `ds200_eth_poll()`, which the other functions
  call, reads CSR0, counts and clears its events, counts the frames sent, and restarts the LANCE
  after a memory error or when it has turned off its receiver or transmitter (after a transmit
  underflow or buffer error).  A program need only call `ds200_eth_peek()` or
  `ds200_eth_receive()` often enough.
- **Receiving.**  Sixteen receive buffers of 1520 bytes, each big enough for a whole frame, are
  in a ring; frames wait there in order until they are read.  When all sixteen are full, further
  frames are lost and counted in `rx_missed`.  Frames with errors (CRC, framing, overflow) are
  counted and dropped.  Multicast frames are filtered by the LANCE's 64-bit hash, through which
  other multicast addresses can pass; the library checks them against its list and drops (and
  counts in `rx_filtered`) those not asked for.
- **Sending.**  `ds200_eth_send()` copies the frame into one of four transmit buffers, pads it
  with zeros to 60 bytes (the LANCE does not), hands it to the LANCE and returns; the frame is
  sent while the program goes on.  When all four are still waiting, it waits for one, for about
  half a second at most, then restarts the LANCE and returns -1 (`tx_timeout`).  The LANCE
  retries collisions itself; a frame that fails 16 times counts in `tx_retry`.
- **Restarts lose frames.**  Changing the flags or the multicast list stops the LANCE and starts it
  again with empty rings, as do the error recoveries above; frames waiting to be read or sent
  are lost, and a frame from `ds200_eth_peek()` must not be used after one.
- **The source address** of a frame is not checked or set by the LANCE: `ds200_eth_header()`
  puts the station address there.
- **Memory.**  The rings and buffers take about 30 KB of the program's `.bss`.  The ring sizes can
  be changed where the library is compiled, with `-DETH_RX_LOG2=n` and `-DETH_TX_LOG2=n` (2^n
  descriptors, n from 0 to 7; 4 and 2 by default).  Everything the LANCE uses must be below
  2 MB, which all RAM is.
- **The counter `heartbeat`** counts transmissions after which the transceiver gave no SQE
  heartbeat signal; with a transceiver that has SQE turned off it counts every frame, which is
  harmless.
- **The console is slow.**  At 9600 baud a line of text takes about 80 ms, during which a busy
  LAN can fill the receive ring.  `netmon` shows this: with its display on, `rx_missed` grows.

The register layouts, bits and descriptor formats are in `hw.h`; `docs/system-image.md` and the
ROM's driver (`src/bootrom.s`, 0x1861bc on) show how DEC used the LANCE.  The library has been
tested in the simulator only.

### The netmon example

`build/NETMON.SYS` (`src/examples/netmon/netmon.c`) shows every frame it receives on the console:
its number, source, destination, type and length, and the MOP message code of MOP frames.  It
listens to the LAT multicast address (09-00-2B-00-00-0F) and the MOP remote console address
(AB-00-00-02-00-00).  Keys: `p` promiscuous mode on and off, `a` all multicast frames, `l` the
LAT address, `d` the display, `s` the statistics, `c` clears them, `v` sends a MOP REQUEST
PROGRAM for "NETMON" to the load assistance address (load hosts that have the file answer with
an ASSISTANCE VOLUNTEER, MOP code 3), `?` help, CTRL/R restarts the unit.

In the simulator, with other stations' traffic:

    build/ds200sim --network mop --network-noise 20 --load build/NETMON.SYS --nvram ds200.nvram

The built-in load host volunteers to any request, so `v` brings a VOLUNTEER back.  On a real
network the simulated unit (`--network eth:NAME`, as root) or a real one loads `NETMON.SYS` from
the LAN's load host (see "Loading a program").

## Loading a program

The unit asks the load host for the file named by its "software" server parameter (NVRAM server
byte 0x4e, `PR0801ENG` by default; up to 9 characters).  The load host adds `.SYS` and looks for
that file; with a Linux or BSD `mopd` it looks in its MOP file directory (`/tftpboot/mop` in most
builds), and some builds want the name in lower case.  There are two ways to load a program:

**Change the software parameter** (the usual way).  Boot the unit with the DECserver software and,
at its `Local>` prompt:

    Local> SET PRIVILEGED
    Password>                        (SYSTEM unless it has been changed)
    Local> DEFINE SERVER SOFTWARE NETMON
    Local> INITIALIZE SERVER

`DEFINE` writes the name into NVRAM, and `INITIALIZE SERVER` restarts the unit, whose boot ROM then
asks for `NETMON`.  Put the program on the load host as `NETMON.SYS`.  The parameter stays set
across power cycles, so every later restart loads the program again.

**Or install the program under the default name**, `PR0801ENG.SYS`, after moving the real one
aside.  This needs nothing on the unit, but every DECserver 200 that loads from that host gets the
program.

To go back to the DECserver software after changing the parameter, either put a copy of the real
`PR0801ENG.SYS` on the load host under the program's name (`NETMON.SYS`), let the unit load it, and
`DEFINE SERVER SOFTWARE PR0801ENG` and `INITIALIZE SERVER` again; or hold the reset switch while
turning the unit on, which restores all of the NVRAM factory defaults (and loses the rest of the
unit's settings).  A program can start a new load at any time with `ds200_restart()`.

The simulator's built-in load host (`--network mop`) serves its `--load` file whatever name is
asked for, so none of this matters there; it does with `--network eth:` or `tap:` and a real load
host.
