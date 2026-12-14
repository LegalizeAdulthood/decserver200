# A DECserver 200 program

This directory is a starting point for your own program for the DECserver 200: a program in C that
the unit's boot ROM loads over the Ethernet with MOP, in place of its own software.  `main.c` is a
copy of the `hello` example; replace it with your own code.

## Starting your own program

1. Copy this directory anywhere you like.  The copy that `make install` put in
   `/usr/local/ds200sim/examples/template` is the one to copy if the SDK is installed.
2. In the `Makefile`, set:
   - `NAME`, the image's name, up to six letters and digits (the program is built as `NAME.SYS`);
   - `SOURCES`, your C source files;
   - `DS200`, where the board support library and `mksys` come from: the installed SDK,
     `/usr/local/ds200sim` (already set in the installed copy), or the DECserver 200 project tree.
     You can also give it on the command line: `make DS200=/path/to/DECserver-200`.
3. Type `make`.

A 68000 cross compiler from GCC is needed, `m68k-elf-gcc` by default; set `CROSS` to its prefix
if it is not on your `PATH`, for example
`make CROSS=/usr/local/gcc-cross/m68k-elf/bin/m68k-elf-`.

An installed SDK supplies the library ready-made, in `DS200/lib/`, and `mksys` in `DS200/bin/`.
With the project tree, the board support library is compiled into `build/` here, from the
project's sources, so the project tree is not changed, and `build/mksys` is built in the project
tree, with the host's C compiler, if it is not there yet.  `build/program.map` is the linker's map
of the program.

## Running it in the simulator

The project's simulator, `ds200sim`, runs the unit's real boot ROM, which loads your program over
a simulated Ethernet from a built-in MOP load host, just as a real unit loads it from a real one.
With the installed SDK, the installed simulator is used; with the project tree, build the
simulator first, once, with `make` at the top of the tree.  Then, here:

    make run

This builds `NAME.SYS` if it is out of date and runs

    ds200sim --rom-even DS200/images/273E5.BIN --rom-odd DS200/images/272E5.BIN \
        --nvram build/ds200.nvram --network mop --load NAME.SYS

What you see, on your terminal, which is the unit's port 1:

1. The boot ROM's self tests, then its load messages:

        Local -901- Initializing DECserver "08-00-2B-1D-20-01" -- ROM BL18, H/W Rev A.A
        Local -902- Waiting for image load
        Local -903- Loading from host "AA-00-04-00-FE-FD"
        Local -904- Image load complete

   Your program starts about 15 simulated seconds after power-up, which takes a second or two
   of real time.  The very first run takes about a minute of simulated time: the simulated NVRAM
   (`build/ds200.nvram`) starts erased, and the ROM writes its factory defaults into it, one byte
   every 10 ms, before it tests and loads.  The file is kept between runs; `make clean` removes
   it.
2. Your program's output.  The library's console is port 1 (`ds200_console_port`), so
   `ds200_printf()` and `ds200_getc()` use your terminal.

Typing CTRL-] and then `q` leaves the simulator; CTRL-] twice sends one CTRL-] to the program.

**Restarts.**  When `main()` returns or the program calls `ds200_restart()`, the boot ROM runs
its self tests and loads the program again, as on a real unit.  The simulator reads `NAME.SYS`
only when it starts, so after rebuilding, quit and `make run` again.

**Time.**  Unless told otherwise, the simulator runs as fast as it can, typically 20 to 30 times
real time.  Your program cannot tell (`ds200_ticks` and every delay follow the simulated
clocks), but you can: an LED that blinks once a second in the program flickers.  To keep to the
wall clock, add `--realtime`.

**Simulator options** go in `SIMFLAGS`:

    make run SIMFLAGS=--realtime
    make run SIMFLAGS="--port 2=tcp:2302"       # port 2 on TCP port 2302 (telnet localhost 2302)
    make run SIMFLAGS="--port 3=pty"            # port 3 on a pseudo-terminal it names
    make run SIMFLAGS="--leds"                  # report the front panel LEDs
    make run SIMFLAGS="--memory 256"            # 256 KB of RAM instead of 384 KB

The simulator never opens a real serial port.

**When something goes wrong.**  An unexpected exception (a bus error, an address error, an illegal
instruction, a stray interrupt) prints

    Exception: vector 0x3, PC 0x1a2c, SR 0x2700

and stops the program; the simulator keeps running until you quit.  `build/program.map`, the
linker's map, tells which function holds the PC (and `m68k-elf-objdump -d build/program.elf`
shows the instructions).  The simulator can help further:

    make run SIMFLAGS="--trace trace.txt"                  # every instruction, with its cycle count
    make run SIMFLAGS="--trace trace.txt --trace-from 140000000"   # from cycle 140000000 on
    make run SIMFLAGS="--dump 0x1600:256"                  # memory, when the simulator stops
    make run SIMFLAGS="-v --log sim.log"                   # more messages, kept in a file

A trace grows quickly, by millions of lines a simulated second, so start it late with
`--trace-from`.  The CPU runs 10,000,000 cycles a simulated second, and the boot ROM's self tests
and the load take the first 14 seconds; `--trace-from 140000000` starts just before your program
starts (on runs after the first).

**Running it without a terminal**, for example in a test: `--seconds S` stops the simulator after
S simulated seconds, and its input can come from a file or a pipe:

    make run SIMFLAGS="--seconds 60" < /dev/null > run.txt

Allow for the first run's minute (see above) when choosing S.

The manual page, `ds200sim(1)`, and `docs/simulator.md` in the project tree describe all of the
simulator's options.

## Loading it on a DECserver 200

The unit asks its MOP load host for the file named by its "software" parameter, `PR0801ENG` by
default.  To have it ask for your program instead, boot it with the DECserver software and, at the
`Local>` prompt:

    Local> SET PRIVILEGED
    Password>                        (SYSTEM unless it has been changed)
    Local> DEFINE SERVER SOFTWARE MYPROG
    Local> INITIALIZE SERVER

and put `MYPROG.SYS` in the load host's directory (`/tftpboot/mop` for most `mopd` builds; some
want the name in lower case).  The setting stays in NVRAM, so the unit loads your program on every
restart.  To go back, put a copy of the real `PR0801ENG.SYS` on the load host as `MYPROG.SYS`, let
the unit load it, and `DEFINE SERVER SOFTWARE PR0801ENG` and `INITIALIZE SERVER` again (or hold
the reset switch at power-up, which restores all of the factory defaults).  Alternatively, install
your program as `PR0801ENG.SYS` and change nothing on the unit.  Your program can start a new load
with `ds200_restart()`.  See "Loading a program" in `docs/sdk.md`.

## What your program must know

- `main()` is called by the startup code after `ds200_init()` has set up the board; when it
  returns, the unit restarts and loads again.
- Do not keep interrupt level 6 masked for more than a millisecond or two: the DRAM is refreshed
  by software, from the DUART0 timer interrupt.
- There is no C library; `ds200/ds200.h` declares what the board support library offers
  (console and serial ports, `ds200_printf()`, time, LEDs, NVRAM, Ethernet, and `memcpy()`,
  `memmove()`, `memset()` and `memcmp()`).  GCC's own headers, such as `<stddef.h>` and
  `<stdint.h>`, can be used.
- The Ethernet library (`ds200_eth_init()`, `ds200_eth_send()`, `ds200_eth_peek()` and the
  rest) is polled: call `ds200_eth_peek()` or `ds200_eth_receive()` often, or received frames
  fill its ring and further ones are lost.  The `netmon` example (`src/examples/netmon/`) shows
  it in use.  In the simulator, `make run SIMFLAGS="--network-noise 20"` adds other stations'
  traffic for your program to receive.

`docs/sdk.md` in the project tree describes the library and the rules in full; chapter "Writing
Programs for the DECserver 200" of the report has the details of the hardware.
