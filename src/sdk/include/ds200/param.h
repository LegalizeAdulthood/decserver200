/*
**
**  param.h - the boot ROM's parameter block and NVRAM layout
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The boot ROM (BL18) keeps a 256-byte parameter block 0x100 bytes below
** the top of RAM, at 0x3ff00, 0x5ff00 or 0x7ff00.  It survives restarts
** and carries the self-test results, the load host and the ROM's entry
** points to the loaded program.  The NVRAM offsets are byte numbers
** within the 2816A EEPROM (byte n is at 0x80001 + 2 * n).  See
** docs/bootrom.md and docs/system-image.md.
**
*/

#ifndef DS200_PARAM_H
#define DS200_PARAM_H

/* Offsets in the parameter block */

#define PB_DEBUG_FLAGS          0x36	/* bit 7: a bugcheck is running */
#define PB_TEST_REPEAT          0x3c	/* self-test repeat count (word) */
#define PB_TEST_FLAGS           0x3e
#define PB_FLAGS                0x48	/* bit 7: load from PB_LOAD_HOST */
#define PB_TEST_RESULTS         0x4a	/* long: self-test status (d6) */
#define PB_NVRAM_STATUS         0x4e	/* long: bad NVRAM block mask */
#define PB_BUGCHECK_PC          0x58	/* long */
#define PB_BUGCHECK_SP          0x5c	/* long */
#define PB_BUGCHECK_SR          0x60	/* word */
#define PB_BUGCHECK_VALUE       0x62	/* long */
#define PB_BUGCHECK_CODE        0x66	/* word */
#define PB_LOAD_HOST            0x68	/* Ethernet address of the load host */
#define PB_DUMP_HOST            0x6e
#define PB_DUMP_MAGIC           0x74	/* "dump" */
#define PB_ROM_DEBUGGER         0x80	/* word: ROM offset of the debugger */
#define PB_ROM_BUGCHECK         0x82	/* word: ROM offset of the bugcheck */
#define PB_ROM_RESTART          0x84	/* word: ROM offset of the restart */
#define PB_SERVER_DEFAULTS      0x9e	/* word: ROM offset of the defaults */
#define PB_PORT_DEFAULTS        0xa0	/* word */
#define PB_ROM_VERSION          0xea	/* counted string, "BL18" */
#define PB_CHECKSUM             0xff

/* Self-test result bits (PB_TEST_RESULTS) */

#define TEST_PORT_FAILED(p)     (1UL << ((p) - 1))
#define TEST_MODEM_FAILED(p)    (1UL << ((p) + 7))
#define TEST_ENET_LOOPBACK      0x00010000ul	/* external loopback failed */
#define TEST_ENET_HEARTBEAT     0x00020000ul	/* no SQE heartbeat */
#define TEST_NVRAM_DEFAULTS     0x00040000ul	/* factory defaults restored */

/* NVRAM blocks (byte offsets); each block ends with an additive checksum */

#define NV_SERVER               0x000	/* 0xa5 bytes */
#define NV_SERVER_SIZE          0xa5
#define NV_ERROR_LOG            0x0a5	/* 0x14 bytes */
#define NV_PORT(p)              (0x0bc + 0x8c * ((p) - 1))	/* 0x8c bytes */
#define NV_PORT_SIZE            0x8c
#define NV_SERVICE(n)           (0x51c + 0x46 * (n))	/* n = 0-9 */
#define NV_SERVICE_SIZE         0x46

/* The server block */

#define NV_SRV_CIRCUIT_TIMER    0x00	/* 10 ms units (default 80 ms) */
#define NV_SRV_KEEPALIVE        0x01	/* seconds */
#define NV_SRV_NUMBER           0x02	/* word */
#define NV_SRV_TYPE             0x04	/* word */
#define NV_SRV_NAME             0x06	/* counted, 16 */
#define NV_SRV_IDENT            0x17	/* counted, 40 */
#define NV_SRV_PRIV_PASSWORD    0x40	/* counted, 6 */
#define NV_SRV_LOGIN_PASSWORD   0x47	/* counted, 6 */
#define NV_SRV_SOFTWARE         0x4e	/* counted, 9: the load file name */
#define NV_SRV_CONSOLE_PORT     0x58
#define NV_SRV_ENABLES          0x59	/* see NV_ENABLE_* */
#define NV_SRV_QUEUE_LIMIT      0x5b
#define NV_SRV_INACTIVITY       0x5c
#define NV_SRV_PASSWORD_LIMIT   0x5d
#define NV_SRV_RETRANSMIT_LIMIT 0x5e
#define NV_SRV_MULTICAST_TIMER  0x5f
#define NV_SRV_SERVICE_GROUPS   0x60
#define NV_SRV_SESSION_LIMIT    0x82
#define NV_SRV_MAINT_PASSWORD   0x83	/* 8 bytes */
#define NV_SRV_NODE_LIMIT       0x8c	/* word */
#define NV_SRV_PROMPT           0x8e	/* counted, 16 */

#define NV_ENABLE_HEARTBEAT     0x01
#define NV_ENABLE_ODT           0x02	/* the ROM debugger */
#define NV_ENABLE_DUMP          0x04
#define NV_ENABLE_NO_LOCK       0x08	/* stored inverted */
#define NV_ENABLE_NO_BROADCAST  0x10	/* stored inverted */
#define NV_ENABLE_ANNOUNCE      0x40

/* The port block (the first bytes; see docs/system-image.md) */

#define NV_PORT_SPEED           0x00	/* receive code << 4 | transmit code */
#define NV_PORT_FORMAT          0x01	/* parity, character size, stop bits */

#endif
