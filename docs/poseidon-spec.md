# The POSEIDON software specification

DEC's Component Product Specification, "POSEIDON Terminal Server Software", version 4.0, is the
design document of the software that became the DECserver 100/200 terminal server software; it is
widely available online as a scanned PDF (`PoseidonTermServerSwSpec_Oct84.pdf`).  POSEIDON was the
development name.  This note relates it to the disassembled firmware.  Page numbers are those of
that PDF.

The cover is dated 17-Oct-84, but the change history (p3) gives version 4.0, "Phase 1 Version",
as 17-Oct-83, the copyright is 1982-1983, and every associated document is from 1982-83; the
cover date is probably a typing error for 1983.  The specification was issued by Richard S.
Bailey (software project leader), reviewed by Jeff Schriesheim, and approved by Steve Seufert,
Jeff Lew and Ray Gruda (POSEIDON project engineer).  The required ship date was the first
quarter of 1985 (p67).

The specification describes the product as planned in 1983, so it differs from the V3.3A
software of the disassembly (BL40, LAT V5.1) in many details.  It is design intent, not a
description of the shipped code; where it and the code disagree, the code is what ran.

## Contents

Product summary (p7); environment (p8-10); software capabilities (p12-28); a LAT overview
(p28-32); the user interface, commands and messages (p32-51); the ROM "microcode" (p52-56);
publications, packaging and installation (p56-59); performance (p59-61); reliability and
maintainability (p62-65); compatibility, costs, schedule and trade-offs (p65-68); and appendices:
a draft SPD (p69-72), the address space, memory and NVRAM layout (p73-75), the LAT circuit and
slot state tables (p76-78), LAT message formats (p79-84), SHOW displays (p85-87), HELP (p88),
error processing (p89-90), downline load (p91), upline dump (p92), hardware requirements (p93)
and outstanding issues (p94).

## What it confirms

- **The memory layout** (p73-75): the ROM at 0x180000 with the diagnostics at its bottom and the
  loader above, the nonvolatile parameters at 0x80000, the DUART page at 0x100000, the Ethernet
  address PROM at 0x1c0000, and at the top of RAM an "Initialization RAM" and a "CRASH/TRAP
  Area" with the stack below them: the ancestor of the ROM's parameter block and bugcheck record.
- **The NVRAM server block** begins as it still does: circuit timer, keep-alive timer, server
  number (2 bytes), server type (2 bytes), name; each block ends with its own checksum, and a
  small "diagnostics parameters" block (hardware status, diagnostic test byte) sits between the
  server block and the per-port blocks, as the error-log block does in the shipped layout.
- **Defaults**: circuit timer 80 ms (range 30-200), server number 0, privileged password SYSTEM,
  logon password ACCESS, console on port 1, ports at 9600 baud with 8 bits and no parity, separate
  input and output speeds.
- **The boot ROM's load sequence** (p53-54, p91), exactly as the ROM does it: REQUEST PROGRAM to
  the load assistance multicast address, the first volunteer taken, REQUEST PROGRAM again to it,
  MEMORY LOAD and REQUEST MEMORY LOAD, and a "dummy PARAMETER LOAD WITH TRANSFER ADDRESS" to end
  the load.  This is why the ROM does not handle MEMORY LOAD WITH TRANSFER ADDRESS.  The messages
  "Initializing", "Waiting for image load", "Loading from host" and "Load failure, timeout", the
  30-second retries, CTRL/P only after a load failure, and no load attempt after a failed external
  loopback are all specified.
- **The upline dump** (p54, p92): "Fatal Bugcheck at ..., SP=..., SR=..., TP=...", REQUEST DUMP
  SERVICE first to the load host and then to the multicast address, and a dump driven by REQUEST
  MEMORY DUMP.
- **Restoring the factory defaults** by holding the reset switch while applying power, done by the
  self-test code (p27-28).
- **The front panel light** (p52, p62): on = good, blinking = a non-fatal failure, off = a fatal
  failure, after which the unit halts.
- **ODT** (p32, p45, p55-56): "a functional subset of the RSX-11 ODT" with the prompt "*",
  entered after a crash, at a breakpoint, with the ODT command, or after the downline load, only
  with a console port and ODT enabled.  ODT, the ODT command and the console setting were
  deliberately left out of customer documentation, which is why they are undocumented in V3.3A.
- **MOP in the ROM** is limited to loopback forwarding and SYSTEM ID (p55); counters and the
  loop requester are in the loaded software.  SYSTEM ID is sent every 10 minutes, ± up to 2.
- **SYSTEM ID's DEC-specific fields** (p26-27): 101 diagnostic status, 102 ROM version number, 103
  software version number, 104 server number, 105 server name, 106 server location.  These are
  the fields 0x65-0x6a of `docs/mop.md`: the self-test results, "BL18", the software version, the
  server number, name and identification.  (0x64, 100, is MOP's communication device field.)
- **Numbered messages**, "LOCAL -nn- text" (p34, p48), numbered "to facilitate use in non-English
  speaking countries", with all English text kept in one place under a conditional assembly
  parameter and the language in the file name (p66): hence the single message and HELP region of
  the image and the "ENG" of PR0801ENG.
- **Version numbers** "Vx.y (caa.bbb)", where the letter c is V for a release, Z for field test,
  **Y for a "base level"** and X for development (p48): so BL18 (the ROM) and BL40 (the image) are
  base levels.
- **An RSX-style image** (p25, p32): the image is updated on the host with EDT (patching), kept in
  the RSX load directory LB:[1,54], and "contains a small header", which fits the RSX task image
  label of PR0801ENG.SYS.
- **LAT**: circuit states halt, start, run and wait; the master and response-requested bits of the
  message type; the slot types Start (9), Data-A (0), Data-B (0xa, with the flow control
  characters) and Attention (0xb); round-robin slot selection and credits.
- **Autobaud** by matching the received bit pattern of a carriage return against tables (p14),
  autoconnect retries every 30 seconds (p18), and INITIALIZE DELAY warnings every minute (p43-44).

## Where the shipped software differs

| Specification (1983)                                  | V3.3A firmware                                            |
|-------------------------------------------------------|-----------------------------------------------------------|
| 68000 "10 MHz, running at 7.35 MHz" (p8, p93)          | the drawings give a 10 MHz CPU clock                       |
| 16 KB ROM, 128 KB RAM, 512 bytes of NVRAM             | 32 KB ROM, 256-512 KB RAM, a 2 KB EEPROM                   |
| the loaded software to fit in 32 KB (p67)             | an image of about 190 KB                                  |
| a 16-byte location after the name                      | a 40-byte identification; later fields moved              |
| one "server flags" byte                               | the enables byte 0x59 and many more parameters            |
| keep-alive default 30 s, range 10-180                 | ROM default 20 s                                          |
| two stop bits by default                              | one stop bit                                              |
| dump disabled by default (p32)                        | dump enabled in the ROM defaults (0x44)                   |
| retransmit limit fixed at 10                          | a server parameter                                        |
| no remote console (p26), no BOOT verification         | the image has RESERVE CONSOLE etc.; the ROM checks the maintenance password |
| a stored image checksum to update after patching       | the image checks itself only against its first pass        |
| the dump request names PS0801ENG.IMG (p92)            | the ROM's REQUEST DUMP SERVICE carries no file name        |
| slot type 0xc Stop, 0xd Reject; 0xf credit withdrawal (p83) | the code follows LAT V5.1, 0xc Reject and 0xd Stop  |
| speeds including 50, 200 and 7200 baud                | baud rate generator set 2, without them                   |
| access codes 0-127                                    | groups 0-255                                              |
| no dial-out, no modem speed select, pins 1-8 and 20 only (p20) | DSRS, SMI and RI, with dual-speed modem support  |
| image names PS0801ENG (no modem control), PS0802ENG (modem control), PS0803ENG ("Reverse POSEIDON") (p31) | PR0801ENG for all |
| terms "host", "terminal", LOGOFF, SHOW HOSTS, "PRIV_LOCAL>" | node, service, port, LOGOUT, SHOW NODES/SERVICES, "Local>" |

The specification says nothing about session management (TD/SMP), the DC7053B gate array,
LOG_PRES_L, the hardware revision field, or the NVRAM block at 0xfb0, all of which came later.

## Of historical interest

- "Reverse POSEIDON" was a planned LAT server for hosts without LAT (p7, p31).
- The non-privileged commands were to match the ROM-based "Voyager" terminal server, and the
  privileged ones were patterned after DECnet's NCP (p65).
- Host software was planned for VAX/VMS (VAX-11 LAT V1.0 on VMS V4.0), RSX-11M/M-PLUS and TOPS-20.
- If memory ran short, the undocumented MONITOR command, ANSI/VT100 local mode, two-level HELP and
  the server name and location were to be dropped (p67-68); all of them shipped.
- One load host was planned per ten units, plus a spare (p57).
