# DECserver 200 firmware reconstruction

The DECserver 200 is a Digital Equipment Corporation Ethernet terminal server of the late 1980s:
a 68000 processor, eight serial ports on four MC68681 DUARTs, an Am7990 LANCE Ethernet
controller and nonvolatile RAM.  Its boot ROM runs the self tests and loads the system image
from a host on the network with the Maintenance Operation Protocol (MOP); the system image
connects the terminals to host computers with the LAT protocol.

This project preserves how the unit works.  It contains the original boot ROM and system image,
commented assembly language sources disassembled from them that assemble back to the original
images byte for byte, the annotations those sources are generated from, documentation of the
hardware, the boot ROM, the MOP load and dump sequence and the system image, a simulator,
`ds200sim`, that runs the original boot ROM and system image, and an SDK for writing programs in C
that the unit loads and runs.

| Image          | Contents                                                              |
|----------------|-----------------------------------------------------------------------|
| 273E5, 272E5   | the boot ROM, version BL18 (even and odd bytes), shared with the DECrouter 200 |
| PR0801ENG.SYS  | the system image, "DECserver 200 Terminal Server V3.3A (BL40) - LAT V5.1" |

## Status

What is known to work, and how it was shown:

- **The disassembly.**  `src/bootrom.s` and `src/pr0801eng.s` assemble back to the original boot
  ROM and system image byte for byte (`make check`), and `mksys` (`src/tools/mksys.c`), given the
  contents of PR0801ENG.SYS, reproduces the original file, header included (also `make check`).
- **The simulator, `ds200sim`, on its own.**  It runs the original boot ROM, which passes all of
  its self tests in normal and in manufacturing mode (injected faults fail the expected tests),
  loads PR0801ENG.SYS from the built-in MOP load host, and reaches the `Local>` prompt.  `make
  test` runs these checks, with other stations' traffic on the simulated network.
- **Host serial ports in the simulator.**  `--port N=serial:DEVICE` connects a simulated port to a
  serial device of the host.  So far it has been tested only with a pseudo-terminal standing in
  for the device (`make test`): logging in, the device following the port's speed, and output
  held, not lost, while the terminal does not read.  Its modem signals and breaks, and real
  serial hardware, are not yet tested.
- **The simulator on a real LAN.**  With `--network eth:NAME`, the simulated unit was loaded with
  PR0801ENG.SYS by the network's own MOP server, heard the LAT service announcements, and served
  LAT sessions to real hosts: a PDP-11 running RSX-11M-PLUS V4.6, a VAX running Ultrix-32 V4.5,
  and an Itanium system running OpenVMS V8.4, which also loaded it, over a wireless
  interface.  On MacOS X on Apple silicon, through its Wi-Fi interface, the unit was loaded by
  `mopd` on another machine, heard the LAT service announcements, and served a LAT session to the
  VAX.
- **The SDK.**  Programs built with it load and run: HELLO.SYS (the console, time, the board
  configuration) and NETMON.SYS (the Ethernet library) in the simulator, both checked by `make
  test`, and NETMON.SYS loaded from a real MOP server with `DEFINE SERVER SOFTWARE NETMON`,
  receiving the LAN's traffic.  The template in `src/examples/template/` builds outside the
  project tree and runs with `make run`.
- **The design report**, `docs/decserver200-design-report.pdf`, builds with `pdflatex`.

Not yet done: the SDK's Ethernet library is polled (there is no interrupt-driven driver) and the
SDK does not drive the modem control signals.  The simulator's known limitations are listed in
`docs/simulator.md`, and the open questions about the hardware and possible further work in
`docs/next-steps.md`.

## Platforms

The sources and tools are built and used on Linux, and on MacOS X on Apple silicon, where the
whole project builds, `make check` passes and the simulator passes its tests (see
`docs/simulator.md`).  They need a GCC cross toolchain for the 68000, GCC and GNU binutils for the
`m68k-elf` target (`m68k-elf-gcc`, `m68k-elf-as`, `m68k-elf-ld`, `m68k-elf-ar`,
`m68k-elf-objcopy`, or the same tools with another prefix), and the host's C compiler; the
simulator alone (`make sim`) needs only the host's C compiler.  `make test` also needs Python 3.
Such a toolchain is readily available; how to obtain or build it is outside the scope of this
project's documentation.

## Building

    make                    # assemble src/*.s into build/
    make check              # prove that build/ matches images/ byte for byte

The cross tools are found through `CROSS`, which defaults to `m68k-elf-`:

    make check CROSS=/usr/local/gcc-cross/m68k-elf/bin/m68k-elf-

`make` builds `build/273E5.BIN`, `build/272E5.BIN` (the two EPROMs) and `build/PR0801ENG.SYS`, the
board support library for C programs (with an Ethernet library) and its examples `build/HELLO.SYS`
and `build/NETMON.SYS`, and, with the host's compiler (`HOST_CC`, default `cc`), the simulator
`build/ds200sim` (`make sim` builds only it) and the two programs the build uses,
`build/interleave` and `build/mksys` (`make tools`).  `make install` installs the simulator
and its manual page under `PREFIX` (default `/usr/local`), and the firmware images and the SDK
in `PREFIX/ds200sim` (see the simulator's manual).  The design report,
`docs/decserver200-design-report.pdf`, and the simulator's manual are kept in the repository so
that LaTeX is not needed; `make` leaves them alone, `make report` and `make sim-manual` rebuild
them with `pdflatex`, and `make manual` rebuilds both.

## Running the simulator

    build/ds200sim --network mop --nvram ds200.nvram

runs the boot ROM's self tests and loads PR0801ENG.SYS from the simulator's built-in MOP load
host; the console port is on the terminal.  Press RETURN twice for `Enter username>` and the
`Local>` prompt; CTRL-] then q quits.  Other ports can be put on TCP ports, pseudo-terminals or
serial devices of the host (`--port 2=tcp:2302`, `--port 3=pty`, `--port 4=serial:/dev/ttyUSB0`),
`--load build/HELLO.SYS` runs an SDK program, and `--mfg-mode` runs the manufacturing self-test
loop.  The simulator's manual is `docs/ds200sim-manual.pdf` (`make sim-manual` rebuilds it), and
its manual page `docs/man/ds200sim.1` (`man -l docs/man/ds200sim.1`, made by `make`); see also
`docs/simulator.md` and `build/ds200sim --help`.

## The disassembly

The sources in `src/` are generated by in-house tools from the original images and the
annotation files in `annotations/`, which hold every label and comment.  Each regenerated source
is assembled and checked against the original image, so a change that would alter a byte is
caught at once.  The annotation format is described in `docs/annotations.md`.

## License

BSD license; see `docs/LICENSE.md`.  The license covers the build programs, the SDK, the
annotations, the simulator and the documentation of this project.  The firmware images in
`images/`, and the code and data the sources reproduce, are the work of Digital Equipment
Corporation.  The Musashi 68000 core in `src/sim/musashi/` is Karl Stenerud's, under the MIT
license, with John R. Hauser's SoftFloat (see `src/sim/musashi/README.md`).

## Documentation

| File                     | Contents                                                     |
|--------------------------|--------------------------------------------------------------|
| `docs/hardware.md`       | the hardware, from the firmware and the schematics: memory map, DUARTs, interrupts, modem control, NVRAM |
| `docs/poseidon-spec.md`  | the 1983 POSEIDON software specification, compared with the firmware |
| `docs/bootrom.md`        | the boot ROM: self tests, parameter block, console, debugger |
| `docs/mop.md`            | the MOP load and dump sequence of the boot ROM               |
| `docs/system-image.md`   | the system image: executive, LAT, ports, commands, parameters |
| `docs/help-text.txt`     | the HELP text of the system image, extracted                 |
| `docs/command-syntax.txt` | the syntax of every command, from the system image's parse tables |
| `docs/annotations.md`    | the annotation file format                                   |
| `docs/decserver200-design-report.pdf` | the full report: the design of the DECserver 200 and its firmware (LaTeX source in `docs/report/`) |
| `docs/sdk.md`            | writing C programs that the DECserver 200 loads and runs (`src/sdk/`) |
| `docs/ds200sim-manual.pdf` | the simulator's user manual: building, options, line and network backends, diagnosis (LaTeX source in `docs/ds200sim/`) |
| `docs/man/ds200sim.1.in` | the ds200sim(1) manual page (`docs/man/ds200sim.1` is made from it by `make`) |
| `docs/simulator.md`      | the simulator, `ds200sim`: usage, options, what is simulated, validation |
| `docs/next-steps.md`     | possible further work, and the questions a schematic could settle |
| `docs/CONTRIBUTORS.md`   | contributors                                                 |

## Directory layout

    Makefile                the build
    README.md               this file
    images/                 the original EPROM and system images
    src/                    the generated, commented sources (bootrom.s, pr0801eng.s), version.h
    src/sdk/                the board support library for C programs (headers, startup, linker script)
    src/examples/           example programs; template/ is a base for your own
    src/sim/                the simulator, ds200sim: one module per device
    src/sim/musashi/        the Musashi 68000 core (third-party, unmodified)
    annotations/            the labels and comments the sources are generated from
    tests/                  the simulator's validation run (make test)
    src/tools/              interleave (the EPROM pair) and mksys (load images), built by make
    docs/                   the documentation
    build/                  build products (made by make)
