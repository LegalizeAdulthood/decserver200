# The DECserver 200 system image PR0801ENG.SYS

PR0801ENG.SYS is the operating software of the DECserver 200, downloaded by the boot ROM from a
load host with MOP (see `docs/mop.md`).  It identifies itself as **"DECserver 200 Terminal Server
V3.3A (BL40) - LAT V5.1"**; the HELP screens carry "Copyright 1988, 1989 Digital Equipment
Corporation".  The commented source is `src/pr0801eng.s`.  This document gives the overall
design; the details, with field offsets, are in the notes of the source.  It is derived from the
code alone; points that are inferred are marked so.

## The file

The file is 194560 bytes.  It is loaded at 0x1400, its first 512 bytes included, so a file
offset plus 0x1400 is the memory address; the code starts at 0x1600 with `jmp 0x42ca`.

The first 512 bytes (0x1400-0x15ff) are an RSX-11 task image label block, with little-endian
words, as made by the RSX task builder or a tool modeled on it:

| Offset | Value              | Meaning                                               |
|--------|--------------------|-------------------------------------------------------|
| 0x00   | RAD50 "DS2$WR"     | task name                                             |
| 0x04   | RAD50 "SYSTEM"     | partition name                                        |
| 0x08   | 0x1600             | base address                                          |
| 0x0a, 0x0c | 0xffff         | highest addresses                                     |
| 0x0e, 0x10 | 0x0bd2         | load size and maximum size, in 64-byte blocks (the file holds 0xbd8 blocks after the header, so this reading is uncertain) |
| 0x14, 0x15 | 1, 1           | number of windows, system id                          |
| 0x18   | 0x4040             | flags                                                 |
| 0x1a   | 95, 3, 20          | probably the build date, 20 March 1995 (inferred)     |
| 0xe8   | 0x1600             | probably the transfer address                         |

The boot ROM does not look at the header; the load host presumably uses it to find the load and
transfer addresses.

| Address           | Contents                                                              |
|-------------------|-----------------------------------------------------------------------|
| 0x1400-0x15ff     | the image header                                                      |
| 0x1600-0x1605     | `jmp 0x42ca`                                                          |
| 0x1606-0x42c9     | initialized data: autobaud tables, the command grammar, the HELP topic tree, keywords, state tables |
| 0x42ca-0x7fff     | startup, the executive (memory, lists, timers, clock, NVRAM writer, bugcheck), the LAT directory and queues |
| 0x8000-0xbfff     | the LAT protocol engine                                               |
| 0xc000-0xffff     | LAT sessions, modem control, the LANCE driver, Local> command actions |
| 0x10000-0x13fff   | serial port drivers, HELP display, login, autobaud, port commands     |
| 0x14000-0x17fff   | SET/DEFINE command actions, the SHOW displays                         |
| 0x18000-0x1e9fb   | more displays, the command interpreter, the message formatter, MOP remote console, loopback, session management (TD/SMP) |
| 0x1e9fc-0x30bff   | messages, display formats, the HELP text (`docs/help-text.txt`)        |
| 0x30b00-0x5ccff   | (not in the file) memory pools and buffers, cleared at startup        |

## Startup

`system_init` (0x42ca) runs at interrupt level 5 with the stack at 0x5db40.  It:

1. clears the RAM variables at 0x800-0x15ff and the pools at 0x30b00-0x5ccff;
2. programs the DUART timers and installs the interrupt vectors (`timers_init`, 0x4b72);
3. copies the Ethernet address PROM to 0x800;
4. takes the self-test results and the NVRAM status from the ROM's parameter block at 0x5ff00
   (to 0x8d6 and 0x8da);
5. copies the server parameters from NVRAM (or from the ROM's factory defaults, when the ROM
   marked the NVRAM block bad) to 0x80c, and fills in a default server name ("LAT_" and the
   Ethernet address in hexadecimal) and prompt ("Local> ") when they are empty;
6. sets up the memory pools, the timers derived from the parameters, and, for each of the eight
   ports, a port block, line contexts, an output buffer and a session block;
7. initializes the ports, builds the port test pattern ("*** DECserver 200 V3.3A Port Test ***"),
   starts the LANCE and the local LAT node and services;
8. writes 0x51 (no self-test failures) or 0x53 to the control latch, and enters the idle loop at
   interrupt level 0.

## The executive

There is no process scheduler: the system runs entirely on interrupts, the clock tick and an
idle loop.

- **Idle loop** (0x5422).  It checks that the stack is at its top (bugcheck 0x215), adds one long
  of the image to a running checksum and compares the total with the first one (bugcheck 0x200
  if the image has been overwritten), restarts the DUART2 timer and feeds the software watchdog,
  runs deferred work, and counts its passes for the CPU load figure.
- **Clock** (`clock_tick`, 0x5512, 100 Hz from the DUART1 timer, run at level 3).  Every tick:
  the timer queue, modem changes, one NVRAM byte, the periodic MOP SYSTEM ID, received frames,
  the LAT circuit timers and queued frames.  Every half second, every second (counters, CPU and
  memory use, keepalives, service announcements), every 30 seconds (connect retries) and every
  minute (node reachability, port inactivity logout, the shutdown countdown) further work.
- **DRAM refresh and watchdog** (0x4bfe, the DUART0 timer, vector 0x77, about every 3.8 ms).  The
  board has no refresh hardware: executing the handler's 256 consecutive instruction words,
  mostly NOPs, from RAM refreshes all 256 DRAM rows.  The handler also counts down a software
  watchdog that the idle loop resets; if it runs out (about 20 seconds, inferred) the system
  bugchecks with code 0x299.
- **Memory.**  Four first-fit pools with 8-byte block headers (the address of the next header,
  bit 0 = in use, and the size): permanent (0x30b00, 0x8844 bytes), dynamic (0x3b700, 0x18ff4),
  reserve (0x54700, 0x4ff4) and small (0x39350, 0x17f4).  `mem_alloc` (0x501a) and `mem_free`
  (0x50f0).  When the dynamic pool runs out, unreachable LAT nodes are purged.
- **Lists.**  Doubly linked: a head (first, last) and elements (next, previous); `list_append`
  (0x5268), `list_remove` (0x5278), `list_insert_sorted` (0x52ce, by name).
- **Timers.**  A delta queue at 0x918 of 0x1e-byte entries (expiry, interval, id, owner, routine,
  argument): `timer_start` (0x5d9a), `timer_cancel` (0x5ee6).
- **NVRAM.**  Writes are queued (`nvram_write`, 0x5d2c) and done one byte per tick, only when the
  byte differs, with a DUART1 OP2 pulse around each write; when a request is finished the
  block's additive checksum is recomputed.
- **Bugcheck** (0x540c).  The caller pushes the PC, SR, a code and a value; the bugcheck sets a
  flag in the parameter block and jumps into the boot ROM's bugcheck routine (through the offset
  the ROM left at parameter block +0x82), which prints 913 and may dump memory to a host.

Bugcheck codes found in the image include:

| Code  | Cause                                      | Code  | Cause                              |
|-------|--------------------------------------------|-------|------------------------------------|
| 0x200 | image checksum mismatch                    | 0x221 | NVRAM address in no block          |
| 0x211 | LANCE memory error                         | 0x226 | out of memory (permanent pool)     |
| 0x212 | LANCE initialization timeout               | 0x227 | bad line state                     |
| 0x214 | LANCE buffer error                         | 0x228 | service node block full            |
| 0x215 | idle loop stack                            | 0x229 | duplicate name, or missing node    |
| 0x216 | list element missing                       | 0x232 | node missing from a service        |
| 0x217 | freeing an unknown block                   | 0x270, 0x271 | session management          |
| 0x220 | bad line terminator                        | 0x299 | watchdog                           |
|       |                                            | 0x300 | the CRASH command                  |

## The LAT protocol

The server implements LAT version 5.1 (Ethernet type 0x6004, fields little-endian), both the
terminal side and host-initiated connections to its ports.

- **Directory** (0x5f54-0x7fff).  Service announcements (message type 0x28) are sent to
  09-00-2B-00-00-0F every multicast timer period, when announcements are enabled, and received
  ones build the lists of nodes (0x928, 0x68-byte blocks) and services (0x930) that SHOW NODES
  and SHOW SERVICES display.  A local service's rating is 105 + 150 × free/ports, or, when no
  port is free and queueing is allowed, 90 × room/limit.  Unreachable nodes age out after a
  number of minutes.
- **Virtual circuits** (0x8000-0xbfff).  Start, Run and Stop messages (header type bits 7-2: 0
  Run, 1 Start, 2 Stop; bit 1 sent by the master; bit 0 response requested), with circuit ids,
  sequence and acknowledgment numbers, the circuit timer and keepalive timer from the server
  parameters, retransmission up to the retransmit limit, and up to 16 circuits.  The circuit
  state machine is table driven (`lat_fsm_event`, 0xa654; table 0x3d74).
- **Slots** (sessions).  Each Run message carries slots of up to 250 bytes: Data-A (0x00),
  Start (0x90), Data-B (0xa0, port characteristics such as speed, parity and flow control
  characters), Attention (0xb0), Reject (0xc0) and Stop (0xd0), with flow control by credits.
  A slot id is (port - 1) × 8 + session.  The session state machine uses the table at 0x3d90.
- **Queued access and solicitation.**  Command (0x30), Status (0x34), Solicit Information (0x38)
  and Response Information (0x3c) messages carry host-initiated connection requests and the
  queue of waiting requests (REMOVE QUEUE, SHOW QUEUE).

## Serial ports

Each port has a 0x352-byte block (pointers at 0x950) whose offsets 0x0e-0x99 are the RAM copy
of its 0x8c-byte NVRAM block.  The receive interrupt handler is reached through a jump
instruction in the block (+0x34c), switched between interactive, PASSALL, PASTHRU and local
modes (0x107d4, 0x10708, 0x1075a, 0x106d2).  The drivers (0x1044c-0x13712) handle character
formats and speeds (baud rate generator set 2), XON/XOFF and CTS/RTS or DSR/DTR flow control,
break, the forward, backward and local switch characters, autobaud, the login with username and
password, the local mode line editor, and the "Local>" prompt.

Modem control (0xd1ea-0xe262) is a table-driven state machine per port (table 0x3da8) over DTR,
DSR, DCD, RI, CTS and RTS, with the dual speed signals, dial and answer timeouts and a hang-up
sequence that holds DTR off for 5 seconds.

Multisession terminals are served by the terminal device/session management protocol (TD/SMP,
0x1d240-0x1e9fb; "030 Session management activated"), with messages framed by DC4 (0x14) and FS
(0x1c).

## The command interpreter

`cmd_execute` (0x1b43e) uppercases the line outside quotation marks and runs it through the
grammar (`parse_run`, 0x1b5c2), a state table in the manner of the RSX/VMS TPARSE facility,
rooted at 0x3756.  Each transition is a word with the type in the high byte (below 0x80 a
literal character; 0x80 always; 0x84 keyword; 0x88 name; 0x8c blanks; 0x90 end of line; 0x94
decimal number; 0x98 hexadecimal number; 0x9c call a sub-grammar) and flags in the low byte
saying which fields follow, in this order: 0x10 a word argument, 0x01 an action routine, 0x02 a
mask, 0x04 an address (with a mask, the mask is ORed into the word at the address, usually the
command flags at 0xfbc; without one, the address receives the number), 0x08 the next state
(0 = accept); 0x20 marks the last transition of the state.  Keywords are stored with a minimum abbreviation length.  SET/DEFINE PORT and
SERVER run the grammar twice: once to check the syntax, then once per port named, storing the
values; DEFINE also writes them to NVRAM.  `docs/command-syntax.txt`, made from the tables by an
in-house tool, lists every command as a tree: keywords with their minimum abbreviations,
arguments, and the action routines each path calls.

The commands are BACKWARDS, BROADCAST, CLEAR, CONNECT, DEFINE, DISCONNECT, FORWARDS, HELP,
INITIALIZE, LIST, LOCK, LOGOUT, MONITOR, PURGE, REMOVE, RESUME, SET, SHOW, TEST and ZERO, plus
the undocumented CRASH (bugcheck 0x300) and ODT (enters the boot ROM debugger, from the console
port, when enabled).  Displays (SHOW, LIST, MONITOR) are produced a line at a time, each line's
completion routine building the next.

Messages are printed by `fmt_print` (0x1be16), whose directives are those of the ROM's
formatter plus Z (zero-filled decimal), T (tab), R (CR LF) and I, K, k, M, which insert the n-th
word of a phrase table (0x20ec9) or of the keyword tables.  Messages are numbered, for example
"Local -703- Value invalid or out of range".

## MOP remote console

The image answers MOP remote console messages (type 0x6002): REQUEST ID with SYSTEM ID,
REQUEST COUNTERS with the Ethernet counters, BOOT (checked against the maintenance password),
and RESERVE CONSOLE, COMMAND AND POLL and RELEASE CONSOLE, which run a pseudo-port 9 named
"REMOTE CONSOLE", so that a host can use the Local> command interface over the network.  It also
answers loopback (0x9000; TEST LOOP sends its own) and IEEE 802.3 TEST and XID frames, and sends
SYSTEM ID to AB-00-00-02-00-00 periodically.

## Parameters in NVRAM

The layouts below are byte offsets within each NVRAM block; byte n of a block is at NVRAM address
0x80001 + 2 × (block start + n).

**Server block** (0xa5 bytes, RAM copy at 0x80c):

| Offset    | Parameter                                               |
|-----------|---------------------------------------------------------|
| 0         | circuit timer                                           |
| 1         | keepalive timer                                         |
| 2         | node number                                             |
| 6         | name (counted, 16)                                      |
| 0x17      | identification (counted, 40)                            |
| 0x40      | privileged password (counted, 6; default SYSTEM)        |
| 0x47      | login password (counted, 6; default ACCESS)             |
| 0x4e      | software, the load file name (counted, 9; default PR0801ENG) |
| 0x58      | console port                                            |
| 0x59      | enables: 0 heartbeat, 1 ODT, 2 dump, 3 lock (inverted), 4 broadcast (inverted), 6 announcements |
| 0x5b      | queue limit                                             |
| 0x5c      | inactivity timer                                        |
| 0x5d      | password limit                                          |
| 0x5e      | retransmit limit                                        |
| 0x5f      | multicast timer                                         |
| 0x60      | service groups                                          |
| 0x82      | sessions limit                                          |
| 0x83      | maintenance password (8 bytes)                          |
| 0x8c      | node limit                                              |
| 0x8e      | prompt (counted, 16)                                    |

**Port block** (0x8c bytes; the port block in RAM holds it at +0x0e): speed (receive and
transmit codes in the two nibbles), character size, parity, stop bits and flow control bits,
the flow control type, modem control, DTR wait, DSR logout, ring and signal check bits, security,
queueing, the terminal type, the preferred or dedicated service, node and destination names,
access (local, remote, none, dynamic) and break handling, the switch characters, the session
limit, the port name, the username, the authorized groups, and the alternate speed.

**Service block** (0x46 bytes, ten blocks): name, identification, flags (defined, connections
enabled, queueing, password), authorized ports, password and rating.

## HELP

The HELP text, about 64 KB of the image, is reached through the topic table at 0x212dc; its
lines are a column byte and NUL-terminated text.  An in-house tool extracts it;
`docs/help-text.txt` is the result.
