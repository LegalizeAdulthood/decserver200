# MOP load and dump in the DECserver 200 boot ROM

This document describes how the boot ROM (273E5/272E5) loads the system image over the Ethernet
with the DECnet Maintenance Operation Protocol (MOP), and how it dumps memory after a fatal
error.  It is derived from the disassembly (`src/bootrom.s`); addresses are those of the ROM
routines.  It has not been checked against a real DECserver 200, but the original ROM, running in
the simulator (`docs/simulator.md`), has loaded PR0801ENG.SYS from a real MOP server on a LAN
with this sequence.  Points that are inferred rather than read directly from the code are marked
so.

## Frames

MOP dump/load frames are Ethernet type 0x6001; MOP remote console frames are type 0x6002.  Every
frame the ROM builds (`mop_build_header`, 0x1845e2) is:

| Offset | Size | Contents                                                |
|--------|------|---------------------------------------------------------|
| 0x00   | 6    | destination address                                     |
| 0x06   | 6    | source address (the station address from the PROM)     |
| 0x0c   | 2    | protocol type, 0x6001 (or 0x6002, 0x9000)               |
| 0x0e   | 2    | MOP length, little-endian: the bytes after this field  |
| 0x10   | 1    | MOP message code                                        |
| 0x11   | ...  | message fields; multi-byte numbers are little-endian   |

The LANCE driver of the ROM discards every multicast frame it receives (`lance_rx_done`,
0x186602), and frames addressed to other stations.  The ROM therefore acts only on unicast
replies; it sends to the multicast addresses but never listens to them.

Multicast addresses used:

| Address           | Use                                |
|-------------------|------------------------------------|
| AB-00-00-01-00-00 | dump/load assistance               |
| AB-00-00-02-00-00 | remote console (SYSTEM ID)         |

## The load sequence

1. **Start-up** (`boot_main`, 0x183936).  After the self tests the ROM prints
   `901- Initializing DECserver "aa-bb-cc-dd-ee-ff" -- ROM BL18, H/W Rev ...` (or "DECrouter";
   DUART1 input IP4 selects which) and any self-test error messages (920-950).  If the Ethernet
   external loopback test failed, no load is attempted: the ROM waits 30, 30, 240, 240 or 960
   seconds, according to a retry count kept in the parameter block (+0xfa), printing message 951
   for delays over one minute, and restarts.

2. **SYSTEM ID.**  A SYSTEM ID message (code 7) with receipt number 0 is sent to the remote
   console multicast address AB-00-00-02-00-00 (`mop_send_system_id`, 0x184958).

3. **REQUEST PROGRAM** (code 8, `mop_send_request_program`, 0x184b80) to the load assistance
   multicast address AB-00-00-01-00-00, or, after a BOOT message that named a host, directly to
   that host (kept in the parameter block at +0x68).  Message 902 "Waiting for image load" is
   printed.  The message is:

   | Bytes                | Field                                                   |
   |----------------------|---------------------------------------------------------|
   | `08`                 | code 8, REQUEST PROGRAM                                 |
   | `01`                 | device type 1                                           |
   | `01`                 | format version 1                                        |
   | `02`                 | program type 2, operating system                        |
   | `09 "PR0801ENG"`     | software ID: the counted file name from NVRAM server parameter byte 0x4e (empty on a DECrouter) |
   | `00`                 | processor 0, the system processor                       |
   | `90 01 01 01`        | information type 400 (datalink type), length 1, value 1 (Ethernet) |
   | `91 01 02 ee 05`     | information type 401 (datalink buffer size), length 2, value 1518 |

   The MOP load timer (`mop_timer`, in seconds, counted by the 100 Hz tick) is set to 30 s.

4. **ASSISTANCE VOLUNTEER** (code 3, `mop_assistance_volunteer`, 0x1843ea).  The first host that
   volunteers while no host is known is taken: its address is stored (RAM 0x580 and parameter
   block +0x68), the load number is set to 0, `903- Loading from host aa-bb-cc-dd-ee-ff` is
   printed, and the same REQUEST PROGRAM is sent again, unicast to that host, with a new 30 s
   timeout.  Later volunteers are ignored.

5. **MEMORY LOAD** (code 2, `mop_memory_load`, 0x1844ac).  Fields: load number (+0x11), load
   address (+0x12, 4 bytes), image data (from +0x16).
   - A load number of 0 always restarts the load sequence.  Any other load number must equal the
     one expected, or the ROM answers REQUEST MEMORY LOAD with error 1 (asking for the expected
     message again).
   - The load address must be even and at least 0x400.  A bad address is answered with error 1
     once; a second bad address in a row aborts the load with message 916 "Invalid image file,
     load aborted": the ROM stops the LANCE and waits forever.
   - The data is copied directly to the load address.  There is no upper bound on the address,
     and the sender is not checked against the volunteer.  (The copy length is the MOP length
     minus 5, one byte more than the data; this is harmless.)
   - Then the expected load number is incremented and the message is acknowledged.

6. **REQUEST MEMORY LOAD** (code 10, `mop_send_request_load`, 0x18458e) acknowledges each load
   message: `0a <load number> <error>`, where the load number is the next one expected and the
   error is 0 (or 1, as above).  The load timer is set to 5 s.  The ROM never retransmits it;
   five seconds without the next message fails the whole attempt (step 8).

7. **PARAMETER LOAD WITH TRANSFER ADDRESS** (code 0x14, `mop_parameter_load`, 0x184646) ends the
   load.  The load number must match.  The parameters (type, length, value; type 0 ends the
   list) of types 1 to 5 (target name, target address, host name, host address, host time) are
   stored in the parameter block at +0xb0, +0xc1, +0xc8, +0xd9 and +0xe0, without a length
   check.  The 4-byte transfer address that follows is stored at RAM 0x588; an odd address aborts
   with message 916.  Otherwise the ROM marks the load complete, prints 904 "Image load
   complete", and sends a final REQUEST MEMORY LOAD with error 0.

   MEMORY LOAD WITH TRANSFER ADDRESS (code 0) is not handled at all, so a load host must end the
   load with a PARAMETER LOAD WITH TRANSFER ADDRESS.

8. **Starting the image** (`start_image`, 0x1841b2).  The ROM waits for console output to finish,
   stops the LANCE, sets the boot state to 0x13 and, if bit 1 of server parameter byte 0x59 is
   set in NVRAM, enters the ROM debugger first.  It then jumps to the transfer address with the
   stack pointer at the parameter block minus 0x1f00, in supervisor mode at interrupt level 0.
   The image itself is not checked: the ROM looks at no header and computes no checksum.

   **On a timeout** the ROM prints 912 "Load failure, timeout", restarts the LANCE, forgets the
   host and tries again from step 3.  From the third attempt on it writes 0x4e or 0x4d to the
   config latch: bits 1-0 select what the DIAG and SOFT front panel LEDs show.  It waits between attempts according to the
   table at 0x1841ee (0, 0, 210, 0, 210, 0 seconds, then 930 seconds for the seventh attempt and
   every one after), printing 951 "DECserver will retry operation in N minutes" for the long
   waits.  Typing CTRL/P on the console after a failed attempt restarts the boot at once.

For PR0801ENG.SYS, whose 512-byte header is loaded too, this means that the load host sends the
file to memory starting at 0x1400 and gives a transfer address of 0x1600 (the `jmp 0x42ca` at
the start of the code).  The header's own contents are not used by the ROM (see
`docs/system-image.md`).

## SYSTEM ID

SYSTEM ID (code 7) is sent at start-up, in reply to a REQUEST ID (to the requester, with its
receipt number), and periodically, every 4 × (15000 + r/10) ticks, where r comes from bytes 4-5
of the station address: about 10 minutes ± 2, the 8-12 minutes MOP specifies.  Its information
fields:

| Type  | Length | Value                                                      |
|-------|--------|------------------------------------------------------------|
| 1     | 3      | MOP version 3.0.0                                          |
| 2     | 2      | functions 0x0001 (loop)                                    |
| 7     | 6      | hardware (station) address                                 |
| 0x64  | 1      | 0x21: communication device (100)                           |
| 0x65  | 4      | diagnostic status (101): the self-test results d7 and d6 (8 bytes follow, although the length says 4) |
| 0x66  | ...    | ROM version number (102), "BL18"                            |
| 0x68  | 2      | server number (104): server parameter bytes 2-3            |
| 0x69, 0x6a | ...| server name (105) and location, now identification (106), cut to 17 bytes |
| 0x6b  | 1      | hardware revision (NVRAM 0x80173)                          |
| 0x70  | 1      | the boot state (below)                                     |
| 0x12c | ...    | 2                                                          |
| 400   | 1      | datalink type 1, Ethernet                                  |
| 401   | 2      | datalink buffer size 1518                                  |

The MOP length the ROM writes into SYSTEM ID counts the length field itself, two more than the
message.  Both this and the 0x65 length look like bugs in the ROM.  The names of the fields
0x64-0x6a (100-106) are those of the POSEIDON specification (`docs/poseidon-spec.md`); 0x67, the
software version, is sent only by the system image, and 0x6b, 0x70 and 0x12c, which the
specification does not have, are inferred.

The boot state (RAM 0x56f, field 0x70):

| Value | State                       | Value | State                       |
|-------|-----------------------------|-------|-----------------------------|
| 0x10  | initializing                | 0x20  | bugcheck                    |
| 0x11  | REQUEST PROGRAM sent        | 0x21  | REQUEST DUMP SERVICE sent   |
| 0x12  | loading                     | 0x22  | dumping                     |
| 0x13  | starting the image          | 0x23  | dump complete               |
| 0x14  | load timeout                | 0x24  | dump failed                 |
| 0x15  | waiting to retry            | 0x30  | invalid image               |

## Remote console messages

On protocol 0x6002 only REQUEST ID (code 5) and BOOT (code 6) are handled; the ROM has no remote
console.  BOOT (`mop_boot`, 0x184898) compares its 8-byte verification field (+0x11), in reverse
byte order, with the maintenance password in NVRAM (server parameter bytes 0x83-0x8a; all zero
means no password).  If bit 0 of the control field is set, the sender is remembered, so that the
next load request goes to it directly.  The unit then restarts.  The verification is skipped if
bit 0 of the NVRAM status word at the fixed address 0x5ff00 + 0x4e is set; on units with 256 or
512 KB of RAM this is not the parameter block, which looks like a bug.

## Loopback

Loopback frames (type 0x9000, `mop_loopback`, 0x184aea) are forwarded when the skip count is even
and the function is 2 (forward data): the skip count is advanced by 8 and the frame is sent to
the forward address.

The ROM also answers IEEE 802.2 XID and TEST frames addressed to DSAP 0 (`llc_xid_test`,
0x1842b4).  It compares the control byte with bit-reversed values (0xc7 for TEST, 0xf5 for XID,
with the poll bit as bit 3), so frames with the standard codes 0xe3 and 0xaf do not match; this
is probably a bug.

## The dump sequence

After a fatal bugcheck (`bugcheck`, 0x1853ea), which prints `913- Fatal Bugcheck PC=..., SP=...,
SR=..., MEM=..., CODE=...`, the ROM dumps memory if bit 2 of server parameter byte 0x59 is set
(the factory default, 0x44, has it set):

1. `mop_dump_main` (0x184c6c) prints 905 "Waiting for image dump" and sends REQUEST DUMP SERVICE
   (code 12, `mop_send_request_dump`, 0x184d94) to the last load host, if one is known:
   `0c 01 01 00 <memory size> 02 91 01 02 ee 05`: device type 1, format version 1, the memory size
   (4 bytes: 0x40000, 0x60000 or 0x80000), "bits" 2, and information type 401, buffer size 1518.
2. Each REQUEST MEMORY DUMP (code 4: address at +0x11, count at +0x15) is answered with MEMORY
   DUMP DATA (code 14): the address, then the requested bytes straight from memory.  The first
   request records the dump host and prints `906- Dumping to host ...`.
3. DUMP COMPLETE (code 1), or a BOOT from the dump host, ends the dump with 907 "Image dump
   complete".
4. On a timeout the ROM prints 914 "Dump failure, timeout" and tries again, to the load
   assistance multicast address, up to four attempts.
5. At the end it prints 908 "Resetting console terminal", updates the parameter block checksum
   and restarts; the restart then loads the image again.

A transmission that fails ten times in a row gives 915 "Transmission failure after ten attempts".

## Where the settings come from

| NVRAM server parameter | Use                                                     |
|------------------------|---------------------------------------------------------|
| byte 0x4e              | counted load file name (default `PR0801ENG`)            |
| byte 0x58              | console port (default 1)                                |
| byte 0x59 bit 0        | Ethernet heartbeat check                                |
| byte 0x59 bit 1        | enter the ROM debugger before starting the image and after a bugcheck |
| byte 0x59 bit 2        | dump memory after a bugcheck                            |
| bytes 0x83-0x8a        | maintenance password for BOOT                           |

The defaults are in the ROM at 0x1837be (`nvram_defaults`); byte n of the server block is at
NVRAM address 0x80001 + 2n.
