# ds200sim: a DECserver 200 simulator

`ds200sim` simulates the DECserver 200 main board well enough to run the original boot ROM
(273E5/272E5, BL18) and, loaded over the simulated Ethernet, the original system image
PR0801ENG.SYS (V3.3A BL40) up to its `Local>` prompt.  It also runs programs built with the SDK
(`docs/sdk.md`), so they can be tried before they go near a real unit.  The firmware is its test
suite: the boot ROM's self tests exercise every device in detail, and they all pass, in normal and
in manufacturing mode.

The serial ports are connected to the simulator's standard input and output, to TCP listeners on
127.0.0.1, to pseudo-terminals the simulator creates, to simulated loopback connectors, or to
serial devices of the host named with `serial:DEVICE`.  The simulator opens a real serial port
only when one is named that way.

## Building

    make                    # builds everything, build/ds200sim included
    make sim                # builds only build/ds200sim
    make install            # installs ds200sim, its manual page, the images and the SDK

The simulator is built with the host's C compiler, `SIM_CC` (default `HOST_CC`, which defaults
to `cc`; `CC` names the 68000 cross compiler in this Makefile), and honors `CFLAGS`, `CPPFLAGS`
and `LDFLAGS`.  It needs no library beyond the C library and libm.  It builds and runs on Linux,
and on MacOS X on Apple silicon, where `make test` passes in full.  TAP interfaces are Linux only;
`eth:` uses a raw socket on Linux and a BPF device on MacOS X.  The 68000 is Musashi 4.60,
vendored unmodified in `src/sim/musashi/` (MIT license; see its `README.md`).

`make install` puts `ds200sim` in `BINDIR` (`PREFIX/bin`) and its manual page in `MANDIR`
(`PREFIX/share/man`), and everything else under `DS200DIR` (`PREFIX/ds200sim`): the three
firmware images and `HELLO.SYS` and `NETMON.SYS` in `images/`, and the SDK (see `docs/sdk.md`)
in `include/`, `lib/`, `bin/` and `examples/`.  `PREFIX` defaults to `/usr/local`, and
`DESTDIR` stages the installation elsewhere; `make install-sim` and `make install-sdk` install
one half or the other.  The simulator reads a default image from `DS200DIR/images` when it is
not under `images/` in the current directory, so build it with the same `PREFIX` it is
installed with.  `make uninstall` removes the files.

## Running

From the top of the project (the default file names are relative to it):

    build/ds200sim --network mop --nvram ds200.nvram

The console port (port 1 with the factory settings) is on the terminal.  The boot ROM runs its
self tests (about 12 simulated seconds), prints

    Local -901- Initializing DECserver "08-00-2B-1D-20-01" -- ROM BL18, H/W Rev A.A
    Local -902- Waiting for image load
    Local -903- Loading from host "AA-00-04-00-FE-FD"
    Local -904- Image load complete

and the system image starts.  Press RETURN (twice: the port autobauds), answer `Enter username>`
with any name, and the `Local>` prompt appears; SHOW SERVER, SHOW PORT, HELP and the other local
commands work.  Type CTRL-] and then q to quit; CTRL-] twice sends one CTRL-].

The first run with a new NVRAM file takes about 20 seconds longer: the NVRAM is erased, so the
simulator holds the reset switch at power-up, and the boot ROM writes the factory defaults, one
byte every 10 ms, as a real unit does.

Unpaced, the simulator runs as fast as it can, typically 20 to 30 times real time; the firmware
cannot tell, since all its timing comes from the simulated clocks.  `--realtime` keeps it to the
wall clock, which is better for interactive use and needed with a real network.

More examples:

    # ports 2 and 3 on a TCP port and a pseudo-terminal; telnet or a terminal program connects
    build/ds200sim --network mop --nvram ds200.nvram --realtime --port 2=tcp:2302 --port 3=pty

    # an SDK program instead of the system image
    build/ds200sim --network mop --load build/HELLO.SYS --nvram ds200.nvram

    # manufacturing mode: the self tests loop, with loopback connectors on all ports
    build/ds200sim --mfg-mode --nvram mfg.nvram --leds --seconds 300

    # a quick automated check: the self tests and the load, then stop
    build/ds200sim -v --network mop --nvram ds200.nvram --seconds 60 < /dev/null

## Running your own programs

A program built with the SDK runs in the simulator just as it would on a unit: the boot ROM runs
its self tests and loads the program from the built-in MOP load host, which serves the file given
with `--load` under whatever name the unit asks for.

From a program directory made from the template (`src/examples/template/`, see `docs/sdk.md`),
`make run` builds the program and runs it:

    make run                                    # NAME.SYS, with build/ds200.nvram as the NVRAM
    make run SIMFLAGS=--realtime                # any further options go in SIMFLAGS
    make run SIMFLAGS="--port 2=tcp:2302"

which is the same as, from the top of the project,

    build/ds200sim --network mop --load path/to/NAME.SYS --nvram path/to/build/ds200.nvram

Things to know:

- The program's console (`ds200_console_port`, port 1) is the terminal; CTRL-] then q quits.
- The program starts about 14 simulated seconds after power-up (cycle 141,000,000 or so; the
  first instruction at 0x1600 is easy to find in a trace), or about a minute in on the first run
  with a new NVRAM file, while the ROM writes the factory defaults.
- When the program returns from `main()` or calls `ds200_restart()`, the ROM tests and loads
  again.  The load file is read when the simulator starts; after rebuilding, start it again.
- An unexpected exception prints `Exception: vector 0x..., PC 0x..., SR 0x...` on the console
  and halts the program; the simulator keeps running.  The linker map, `build/program.map` in the
  program directory, locates the PC; `--trace FILE --trace-from 140000000` traces the program
  from its start, and `--dump ADDR:LENGTH` shows memory when the simulator stops.
- `--seconds S < /dev/null` runs a program without a terminal, for tests.

The template's `README.md` covers all of this in more detail.

## Options

| Option | Meaning |
|--------|---------|
| `--rom-even FILE`, `--rom-odd FILE` | the EPROM images (default `images/273E5.BIN`, `images/272E5.BIN`, or the installed copies) |
| `--nvram FILE` | keep the NVRAM (the 2816A EEPROM) in FILE; without it, the NVRAM starts erased and is lost at exit |
| `--ethernet ADDRESS` | the station address in the address PROM, `AA-BB-CC-DD-EE-FF` or with colons (default 08-00-2B-1D-20-01) |
| `--memory KB` | 256, 384 (the default) or 512; 512 with `--router` unless given |
| `--router` | strap the board as a DECrouter 200 (DUART1 IP4 low) |
| `--dec423` | the DEC423 build: no modem gate array (DUART1 IP5 low) |
| `--mfg-mode` | manufacturing mode (DUART2 IP4 low): the self tests repeat forever; every port not given with `--port` gets a loopback connector, and there is no console |
| `--reset-switch` | hold the reset switch during the first simulated second: the boot ROM restores the NVRAM factory defaults |
| `--no-heartbeat` | the transceiver gives no heartbeat (SQE) after a transmission |
| `--no-modem-signals` | do not assert DSR and DCD on connected ports |
| `--fault NAME` | inject a fault (repeatable): `prom-checksum` (a bad address PROM checksum), `rom-crc` (a flipped ROM bit), `no-transceiver` (nothing comes back through the transceiver), `no-heartbeat`, `tick-timer` (the DUART1 timer never counts), `nvram-checksum` (a corrupted server parameter byte, in memory only) |
| `--network KIND` | `none` (the default: a transceiver and no network), `mop` (the built-in MOP load host), `tap:NAME` (an existing Linux TAP interface) or `eth:NAME` (an Ethernet interface itself, raw; needs root) |
| `--network-noise N` | add N frames a second of other stations' traffic (broadcasts, LAT and MOP multicasts, unicasts to other stations) to the chosen network, to test the firmware as on a busy LAN |
| `--load FILE` | the file the MOP load host serves (default `images/PR0801ENG.SYS`, or the installed copy) |
| `--console BACKEND` | connect the console port to BACKEND (default `stdio`; `none` for no console).  The console port is the one the NVRAM names (server parameter byte 0x58), port 1 when the NVRAM is erased |
| `--port N=BACKEND` | connect port N (1-8) to BACKEND; overrides `--console` for that port |
| `--realtime` | keep simulated time to the wall clock |
| `--cycles N`, `--seconds S` | stop after N CPU cycles (10 MHz; decimal, or hexadecimal after `0x`) or S simulated seconds |
| `--keep-running` | do not stop when the boot ROM halts after a self-test failure |
| `--leds` | report the front panel LEDs on standard error when they change (at most 20 times a simulated second) |
| `--trace FILE` | write an instruction trace (time, address, disassembly) to FILE |
| `--trace-from N` | start the trace at cycle N |
| `--log FILE` | copy the simulator's messages (and the `-v` ones) to FILE, which is replaced at each start |
| `-v`, `--verbose` | more messages: the LANCE initializations, the MOP load, the watchdog, parity errors, and at exit the NVRAM error log, the self-test results and the LEDs |
| `--dump ADDR:LENGTH` | print memory (hexadecimal) when the simulator stops |
| `--config FILE` | read options from FILE: the long options without the dashes, one per line, the value after a space or `=`, `#` comments; command line options are applied after it |
| `--help`, `--version` | show the help, or "ds200sim" and the version from `src/version.h` |

The backends of `--console` and `--port`:

| Backend | Connection |
|---------|------------|
| `stdio` | standard input and output (one port).  When standard input is a terminal it is put in raw mode (and restored at exit); CTRL-] then q quits.  With pipes, input is held until the port's receiver is enabled, and end of input is ignored |
| `tcp:PORT` | a listener on 127.0.0.1:PORT, raw bytes, one client at a time |
| `pty` | a new pseudo-terminal (`posix_openpt`); its name is printed |
| `loopback` | a loopback connector: transmit data to receive data, RTS to CTS, DTR to DSR and DCD, DSRS to SMI and RI |
| `serial:DEVICE[,local]` | a serial device of the host, such as `/dev/ttyUSB0`: opened exclusively and raw, and restored at exit.  It takes the speed, character size, parity and stop bits the firmware gives the port's DUART channel; DTR (from the gate array; always on the DEC423 build) and RTS (the DUART's pin) drive the device's, and its CTS, DSR, DCD and RI are passed to the port.  `,local`, or a device without modem control lines, makes CTS, DSR and DCD asserted and RI not.  Breaks pass both ways, a character received with an error arrives with a framing error, and the transmitter waits while the device is behind, so that nothing is lost.  Tested only with a pseudo-terminal standing in for the device: the modem signals and breaks are untested |
| `none` | nothing connected |

A port counts as connected (CTS asserted, and DSR and DCD on the modem build) while stdio is open,
a TCP client is connected, or the pseudo-terminal exists; a serial device's own CTS, DSR and DCD
are used instead.  Characters from the stdio, TCP and pseudo-terminal backends reach the port at
the port's own speed, whatever it is set to; so autobaud always settles on its first trial speed
(4800), which makes no difference to a TCP or pseudo-terminal user.

Exit status: 0 when the simulator stops (the time limit, CTRL-] q, a signal), 1 for a usage error,
2 for a set-up error (a missing file, a port in use), 3 when the boot ROM halts in one of its hang
loops after a self-test failure (the NVRAM error log is reported).

## The network and the MOP load host

The LANCE exchanges frames with a backend; the transceiver itself is always there, so the external
loopback test passes with any backend (unless the `no-transceiver` fault is injected).

`--network mop` is a built-in MOP load host at AA-00-04-00-FE-FD.  It answers a REQUEST PROGRAM to
the load assistance multicast address with an ASSISTANCE VOLUNTEER, and, when the unit asks it
directly, sends the whole load file, its 512-byte header included, in MEMORY LOAD messages of 1000
bytes, one for each REQUEST MEMORY LOAD, ending with a PARAMETER LOAD WITH TRANSFER ADDRESS (no
parameters).  The load address and the transfer address come from the RSX task header: the word
at 0x08 less 0x200 is the address of the file's first byte, the word at 0xe8 the transfer address
(0x1400 and 0x1600 for PR0801ENG.SYS and for SDK programs).  It ignores everything else: SYSTEM ID,
LAT, and a dump request after a bugcheck (the ROM then times out with 914 and loads again).

`--network tap:NAME` attaches to an existing TAP interface (Linux only, and only with permission to
use it) and exchanges frames as they are; a real MOP server such as `mopd` and LAT hosts can then
be reached.  Use it with `--realtime`.

## Using the Ethernet interface directly (as root)

`--network eth:NAME` puts the simulated unit straight onto the network of the Ethernet interface
NAME, with no bridge and no TAP interface to set up, and without disturbing the machine's own
networking.  On Linux it needs root (or the `CAP_NET_RAW` capability):

    # build/ds200sim --network eth:eth0 --realtime --ethernet 08-00-2B-1D-20-42 --nvram ds200.nvram

Replace `eth0` with your Ethernet interface (`ip link` lists them).  The simulator opens a raw
packet socket on the interface and sends the unit's frames out of it as they are.  Because the
unit has a station address of its own, the simulator puts the interface in promiscuous mode for
as long as it runs; the kernel ends that when the simulator exits, however it exits.  It also
joins the multicast groups a DECserver listens to (LAT service announcements and solicitations,
MOP dump/load and remote console, Ethernet loopback assistance), which a wireless interface needs
even in promiscuous mode.  Frames that other programs on this machine send out of the interface
reach the simulated unit as well, so a load host or LAT software on this machine works, as do the
real hosts on the LAN.  The unit's own frames are not passed back to it.

On MacOS X the simulator uses a BPF device (`/dev/bpf0`, `/dev/bpf1` and so on) instead of a raw
socket, and works in the same way.  Run it as root: read and write access to the BPF devices (as
given, for example, by the ChmodBPF set-up that Wireshark installs) is enough to send and receive,
but joining the multicast groups needs root, and without them a wireless interface drops the LAT
service announcements.  The simulator leaves the groups again when it stops.  The interfaces are
named `en0`, `en1` and so on (`ifconfig -l` lists them, and `networksetup -listallhardwareports`
says which is which; on many Macs `en0` or `en1` is the Wi-Fi).  On a Mac, over a wireless
interface, the unit has been loaded with PR0801ENG.SYS by `mopd` on another machine, has received
the LAT service announcements, and has served a LAT session to a VAX running Ultrix-32 V4.5.

Give the unit an Ethernet address that no real unit on the LAN uses (`--ethernet`), and use
`--realtime`, or its MOP timers expire before real hosts can answer.  A wired interface is best.  A
wireless interface can send frames only from its own address: frames from any other address are
dropped by the driver or the access point, although they still appear in a tcpdump on the interface.
On a wireless interface, give the unit the interface's own address (`--ethernet` with the address
`ip link show` gives, or on MacOS X the `ether` line of `ifconfig en0`) and set up the load host
for that address; this has been tested and works on Linux.  MacOS X may use a "Private Wi-Fi
Address" that changes; use the address `ifconfig` shows at the time.  The simulator notices that the
unit has the interface's own address and says so.  It then gives the unit only the MOP, LAT,
loopback and 802.3 frames sent to that address, and leaves the machine's own traffic (IP, ARP and
the rest) to the machine: among that traffic the boot ROM loses MOP replies and its loads fail.
Stop the machine's own LAT software (`latd`) while the simulator runs: it receives the LAT frames
sent to the shared address too, answers them for circuits it does not know, and the hosts then
refuse the unit's connections ("Communication protocol error").

On a real LAN (December 2026) the simulated unit was loaded with PR0801ENG.SYS by the network's MOP
server, received the LAT service announcements of the hosts, and served LAT sessions to a real
PDP-11 running RSX-11M-PLUS V4.6, a real VAX running Ultrix-32 V4.5 and an Itanium system
running OpenVMS V8.4; OpenVMS loaded it over a wireless interface.  On MacOS X, over the Mac's
Wi-Fi interface, it was loaded by `mopd` and served a LAT session to the VAX.

## Setting up a TAP interface on Linux

The simulator does not create the interface; it attaches to one that already exists, through
`/dev/net/tun`.  Creating the interface needs root once; after that, the simulator runs as an
ordinary user if the interface is created for that user.  This procedure has not yet been tried
with the simulator (the TAP backend is untested; see "Limits").

The commands marked `#` are run as root (in a root shell from `su -`, or one at a time with
`su -c '...'`); the others as your own user.  In a root shell `$USER` is `root`, so the user's name
is written out below as `yourname`.

**1. Create a persistent TAP interface owned by your user, and bring it up:**

    # ip tuntap add dev ds200tap mode tap user yourname
    # ip link set ds200tap up
    # ip tuntap show

The last command should list `ds200tap: tap persist user <your uid>`.  If the first command fails
with "open: No such file or directory", the TUN/TAP driver is not loaded: `# modprobe tun`, and
try again.  The name is your choice (at most 15 characters).  The interface lasts until it is
deleted or the machine restarts; to make it permanent, create it from your distribution's network
configuration (systemd-networkd `.netdev` file, NetworkManager, or `/etc/network/interfaces`).

(If you can run the simulator as root, `--network eth:NAME`, above, needs none of this.)

**2. Connect it to something.**  There are two ways.  Start with the first: it cannot disturb the
machine's own networking, and it tests everything the simulator does.  Bridge to the real Ethernet
only when other machines on the LAN must see the simulated unit, and only from the machine's own
console.

*A private network on this machine* (the simplest, and harmless to the rest of the LAN): run the
load host, and any LAT software, on the TAP interface itself.  Nothing else is needed; the
simulated unit and the programs on this machine see each other's frames, including multicasts.
For example, with `mopd` (the Linux/BSD MOP server; see its manual page for the exact options of
your version):

    # mopd ds200tap

*The real Ethernet*: put the TAP interface and the machine's Ethernet interface in a bridge, so
that the simulated unit appears on the LAN beside the real DECservers and hosts:

    # ip link add br0 type bridge
    # ip link set br0 up
    # ip link set ds200tap master br0
    # ip link set eth0 master br0

Replace `eth0` with the name of your Ethernet interface (`ip link` lists them).  **The moment the
Ethernet interface joins the bridge, the machine loses its network connection**: the interface's
IP address stays on it but no longer works, and must be moved to `br0` (for example
`# dhclient br0`, or the static address and default route moved from `eth0` to `br0` with
`ip addr` and `ip route`).  If connectivity is lost, `# ip link del br0` restores it.  Do
not do this over a remote login through that interface, or the connection will drop.  On a machine
managed by NetworkManager, create the bridge with `nmcli` instead, so that NetworkManager does not
undo it.  A wireless interface usually cannot be bridged this way.

**3. Give the unit an Ethernet address of its own.**  On a shared LAN the default address,
08-00-2B-1D-20-01, may clash with a real unit; choose one that is not in use:

    $ build/ds200sim --network tap:ds200tap --realtime --ethernet 08-00-2B-1D-20-42 --nvram ds200.nvram

**4. Put the load image where the load host finds it.**  The unit asks for the file named by its
"software" parameter, `PR0801ENG` by default (`DEFINE SERVER SOFTWARE` changes it).  `mopd` looks
for it in its MOP file directory (`/tftpboot/mop` in most builds) as `PR0801ENG.SYS`; some builds
expect the name in lower case.  An SDK program (`build/HELLO.SYS`) is served the same way, under
the requested name.  `--realtime` matters here: without it the simulated unit runs many times
faster than real time, and its MOP timers expire before a real host can answer.

**5. Watch the traffic** if something does not work (MOP load and dump 0x6001, remote console
0x6002, LAT 0x6004, loopback 0x9000):

    # tcpdump -i ds200tap -e -n 'ether proto 0x6001 or ether proto 0x6002 or ether proto 0x6004 or ether proto 0x9000'

The unit sends SYSTEM ID to AB-00-00-02-00-00 and REQUEST PROGRAM to AB-00-00-01-00-00 as soon as
its self tests finish; if those frames appear and no ASSISTANCE VOLUNTEER comes back, the problem
is on the load host's side.

**6. Remove the interface** when done (and the bridge, after giving the Ethernet interface its
address back):

    # ip link del ds200tap
    # ip link set eth0 nomaster
    # ip link del br0

## The NVRAM and the front panel

The NVRAM file is 2048 bytes, NVRAM byte n at file offset n (address 0x80001 + 2n); every write
goes to the file at once.  A new or all-0xff NVRAM is treated as an erased part from the factory:
its hardware revision bytes (0xb9, 0xba and the checksum 0xbb, which only the factory set) are set
to revision "A.A", and the reset switch is held at power-up so that the boot ROM writes the
factory defaults.  Without the revision bytes the ROM would report 932 "Hardware revision level
checksum error" on every start.

The four LEDs are power, DIAG and SOFT (chosen by config latch bits 1-0 and the self-test LED,
DUART3 OP3) and network (latch bit 5, or a frame received).  After a clean start the system image
writes 0x51 to the latch, and DIAG and SOFT both follow the self-test LED, which is on.

## What is simulated

| Part | Behavior |
|------|----------|
| 68000 | Musashi as a 68000 at 10 MHz: all instructions, exceptions with 68000 frames, address errors, trace, vectored interrupts (the board supplies every vector), run in slices of about 128 cycles |
| Bus timing | two wait states on every CPU bus cycle, plus the prefetch words Musashi does not fetch (see "Inferences") |
| Memory | 256/384/512 KB of RAM in 128 KB banks (absent banks read 0xffff, ignore writes); the ROM at 0x180000 and, until DUART3 OP2 enables the RAM, at 0 (writes ignored); A20-A0 decoded, every region repeating as the board's partial decoding makes it |
| Parity | a flag per byte, written bad while DUART0 OP2 (high bytes) or DUART2 OP2 (low bytes) is low; with latch bit 6 set, reading a bad byte sets the parity flip-flop: level 7, LANCE reset, cleared by the level 7 acknowledge |
| Interrupts | the encoder: vector 0x40 + 8 × level + source, the highest source first; all sources are levels |
| DUARTs | four 2681s: MR1/MR2 and the MR pointer, both baud rate sets, the timer as a rate, character timing from rate and format, all CR commands, 3-deep receive FIFO with the shift register and overrun, holding and shift registers, SR, character and block error modes, break, local loopback, auto echo, remote loopback, ISR/IMR and the interrupt output, the input port with IPCR change detection, OPR, OPCR pin functions, counter and timer modes with all clock sources, START/STOP |
| Looped lines | in local loopback and with a loopback connector the line is simulated bit by bit: the receiver finds start bits and samples at its own rate, so speed mismatches give framing errors and breaks are received as breaks |
| Wiring | straps on the input ports, CTS (or RTS in test mode or with a loopback connector), DUART 2/3 timers clocked by DUART0's OP3, the timer interrupts (levels 6 and 2), the RXINT/TXINT outputs (levels 5 and 1), EEPROM arm, parity forcing, RAM enable, LED |
| Config latch | write only; bit 7 forced, releasing the DUARTs; LED selection; test mode; parity enable |
| Watchdog | the flip-flop, WATCH_DOG_L, latch bits 2 and 3, WARM_CLR: latch cleared, DUARTs, LANCE and gate array reset, and a bus error |
| EEPROM | 2816A, toggle-armed by DUART1 OP2, one write per arming, status on DUART0 IP5, kept in a file |
| Address PROM | DEC format with checksum and test pattern |
| Gate array | DTR, DSRS; DSR, DCD, RI, SMI with change interrupts cleared by reading; test-mode loopback; absent on the DEC423 build |
| LANCE | CSR0-3, init block by DMA, BSWP, descriptor rings with chaining, OWN, ERR/BUFF/OFLO/CRC/MISS/RTRY/LCAR, FCS generation (unless DTCR) and checking, physical, broadcast, multicast (LADRF hash) and promiscuous filtering, internal and external loopback, forced collisions, heartbeat (CERR), level 3 interrupt, 0.8 µs a byte on the wire |
| Front panel | the four LEDs (`--leds`), the reset switch |

## Inferences about the hardware

These are not in the drawings or the data sheets; the firmware needs them, and the simulator
follows the firmware:

- **Wait states.**  Every CPU bus cycle has two wait states (six clocks).  Self test 06 must see the
  first DUART0 timer interrupt, 3.80 ms after starting the timer, between steps 181 and 186 of a
  delay loop of 146 clocks and 30 bus cycles; only two wait states give that (206 clocks, 184
  steps).  Self test 09 agrees (14 steps of 12-15).  Musashi fetches one word fewer than a 68000
  when a one-word instruction changes the flow, and two fewer when DBF falls through; the
  simulator adds those bus cycles.
- **Timer mode.**  The DUART timer output starts high on START and the interrupt status bit is set
  as it goes low, so a handler that restarts its timer gets one interrupt per preset count (the
  100 Hz tick from 1.8432 MHz / 0x47e0).
- **The EEPROM arm is a toggle.**  A second DUART1 OP2 pulse disarms the EEPROM: self test 14 does
  this on its later passes instead of writing.
- **LANCE.**  STOP clears CSR3 (self test 27 sets BSWP and self test 28, which needs it clear, only
  sets STOP); INIT and STRT act only when they are set while clear (the firmware writes CSR0 back as
  it read it to clear the interrupt bits); initialization takes about 10 µs (the boot ROM waits only
  some 50 µs for IDON); no CERR in internal loopback.
- **Address decoding.**  A23-A21 are ignored and each region repeats: with autobaud set, the system
  image writes through a null port pointer to 0xfffffc, which on the board lands in the ROM.
- **Modem gate array.**  In test mode DTR loops to DSR and DCD, DSRS to SMI and RI; each input
  register's change interrupt is withdrawn when it is read.
- **DUART reset.**  The input port can be read while the DUARTs are held reset (the ROM reads the
  manufacturing mode strap before its first latch write).
- **Bus error.**  WARM_CLR's BERR is taken as a 68000 group 0 exception between slices
  (Musashi's `m68k_pulse_bus_error()` builds a 68010 frame and must be called from inside a memory
  access).

## Limits

- Musashi does not count the 68000's clocks exactly in every case, and the wait-state model is an
  average; the firmware's timing checks pass with a comfortable margin.
- A CPU stopped by STOP is not woken by a bus error (the firmware never uses STOP).
- The boot ROM supports 384 KB (server strap) and 512 KB only: with 256 KB, or a router at
  384 KB, self test 03 fails, as it would on such a board.  PR0801ENG.SYS keeps the ROM parameter
  block at the fixed address 0x5ff00, so it runs only with 384 KB (with 512 KB it bugchecks).
- Breaks are not sent to or received from the stdio, TCP and pseudo-terminal backends, and they
  drive no modem signals other than CTS, DSR and DCD; only `serial:` passes breaks and the real
  modem signals.
- The MOP load host does not take dumps and serves one file; there is no LAT host inside the
  simulator.  The raw Ethernet backend has been used on a real LAN (see "Validation"); the TAP
  backend has not yet been run against a real network.
- Snapshots and a debugger are not implemented.

## Validation

The firmware is the test suite.  Runs on this machine with the commands shown (automated with
pipes, `--seconds` and a small script that waits for output and types input), then on a real
network:

- **On a real LAN** (December 2026, `--network eth:NAME` as root, `--realtime`): the boot ROM's
  self tests passed with the LAN's traffic present; the network's MOP server answered the ROM's
  REQUEST PROGRAM and loaded PR0801ENG.SYS; the system image received the LAT service
  announcements of the hosts on the LAN; and LAT sessions to a real PDP-11 running
  RSX-11M-PLUS V4.6, a real VAX running Ultrix-32 V4.5 and an Itanium system running OpenVMS
  V8.4 worked.  The OpenVMS system also loaded the unit, over a wireless interface with the
  interface's own address.  On MacOS X on Apple silicon, over its Wi-Fi interface with the
  interface's own address, the unit was loaded by `mopd` on another machine, received the LAT
  service announcements, and served a LAT session to the VAX.

1. **Self tests, banner, load, `Local>`.**  With a new NVRAM and `--network mop`: no self-test
   failure, no warning, the defaults written, "901 Initializing DECserver", "902", "903 Loading
   from host AA-00-04-00-FE-FD", "904 Image load complete"; then RETURN, `Enter username>`,
   `Local>`; SHOW SERVER, SHOW PORT, SHOW USERS, SHOW COUNTERS, HELP and LOGOUT give their
   normal output.  The image ran idle for 1500 simulated seconds without a watchdog reset.
2. **Manufacturing mode.**  `--mfg-mode` for 400 simulated seconds: 14 complete passes of all the
   self tests (01-38, with the RAM march test, the external loopback framing test and the modem
   and RTS/CTS tests through the loopback connectors) and no failure.  Self test 06 sees its
   interrupt at step 184 (181-186 allowed), self test 09 at step 14 (12-15).
3. **Faults.**  `prom-checksum`: self test 12 fails with code 2 (checksum mismatch);
   `rom-crc`: self test 11 fails with code 1, d2 = 0x28bf0d62 (the stored CRC); `tick-timer`: self
   test 09 fails with code 1; `nvram-checksum`: 930 "Server parameters checksum error" and 931
   "Factory-set server parameters applied"; `no-transceiver`: 941 "Transceiver loopback error",
   942 "Image load not attempted", 950; `no-heartbeat`: self-test status bit 17.  A failing self
   test logs itself in the NVRAM and stops the ROM in its hang loop, which the simulator reports
   (exit status 3).
4. **SDK programs.**  `--load build/HELLO.SYS`: the program prints its banner, the Ethernet
   address, 384 KB, the model and the load host, echoes typed characters, shows the time on
   CTRL/T, and CTRL/R restarts the unit, which loads it again.  `--load build/NETMON.SYS
   --network-noise 30`: the SDK's Ethernet library receives broadcasts and the LAT and MOP
   multicasts it asked for and no others, frames to other stations in promiscuous mode only, and
   the built-in load host's ASSISTANCE VOLUNTEER to a REQUEST PROGRAM it sends; ten frames sent
   in a row pass through its four transmit buffers without errors.
5. **Backends.**  Ports on `tcp:` and `pty` each reach `Enter username>` and `Local>` (two users
   logged in at once); a stdio console on a pseudo-terminal is put in raw mode, quits on CTRL-] q
   and is restored; `--realtime` paces the run to the wall clock.  A `serial:` port on the slave
   side of a pseudo-terminal pair reaches `Local>`; the device follows `SET PORT 2 SPEED 2400`;
   and with the terminal not reading, more output than the pseudo-terminal holds arrives whole.

## Design

One C module per device, in `src/sim/`, sharing `sim.h`:

| File | Contents |
|------|----------|
| `main.c` | options, the configuration file, set-up, the main loop |
| `cpu.c` | Musashi's memory callbacks: the memory map, ROM overlay, parity, wait states, the bus error, the trace |
| `interrupts.c` | the priority encoder and the interrupt acknowledge |
| `board.c` | the wiring of the DUART pins: straps, CTS, timer clocks, interrupt requests, watchdog, EEPROM arm, RAM enable |
| `latch.c` | the config latch, the watchdog flip-flop and WARM_CLR, the LEDs |
| `duart.c` | the four DUARTs, with the looped-line model |
| `eeprom.c`, `prom.c`, `gatearray.c` | the NVRAM, the address PROM, the modem gate array |
| `lance.c` | the LANCE |
| `network.c`, `mop.c` | the network backends, the MOP load host |
| `line.c` | the serial line backends |
| `musashi_conf.h` | the Musashi configuration (`-DMUSASHI_CNF`) |

Simulated time is the master clock, counted in CPU cycles from power-up.  The CPU runs in slices
of about 128 cycles; before any I/O access, at an interrupt acknowledge and after each slice,
every device is brought up to the current time (`board_sync`), so device time follows the CPU
exactly.  A device that raises an interrupt above the current level ends the slice, so that the
interrupt is taken at once.  Every simulated millisecond the main loop moves data to and from the
host without blocking, reports the LEDs, looks for a halted boot ROM, paces to the wall clock with
`--realtime`, and checks the time limit.
