# Possible next steps

Work that would extend the reconstruction, recorded for later.

## Tools and documentation

1. **Name and describe the data area of the system image.**  The messages and display format
   strings at 0x1e9fc-0x30bff are emitted as readable `.ascii` lines, but many still have only
   automatic `D...` labels.  Name them (for example by message number) and type the format and
   pointer tables, in a new annotation fragment.
2. **Check the MOP description against a real load.**  The original ROM, in the simulator, has
   been loaded by a real MOP server (December 2026), which confirms the sequence.  A capture of a
   load of a real DECserver 200 would still confirm the details: the REQUEST PROGRAM fields, the
   load and transfer addresses the host uses, the timing, and the SYSTEM ID fields.

## Hardware questions still open

The engineering drawings (MP01827 and the earlier MP01828) settled most of
the hardware questions (see `docs/hardware.md`).  These remain:

- The internal register map of the DC7053B modem gate array, and how its change interrupts are
  cleared (the firmware reads each input register twice); the drawings show only its pins.  No
  documentation of the chip is known, so what `docs/hardware.md` says about it is inferred from
  how the firmware uses it.
- Whether the DUART counter/timers interrupt once per preset count, as the firmware's 100 ticks
  per second imply (each handler restarts its timer), and so the exact watchdog period.
- What LOG_PRES_L on DUART2 IP5 is for (DEC423 builds, wired from port 1's RI line through W22).
- What the NVRAM block at offset 0xfb0 (byte 0x7d8) holds.
