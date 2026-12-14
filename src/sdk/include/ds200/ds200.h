/*
**
**  ds200.h - the DECserver 200 board support library
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** A program built with this library is loaded by the boot ROM over the
** Ethernet with MOP, like PR0801ENG.SYS, and started at 0x1600.  The
** startup code (crt0.S) takes over the interrupt vectors, keeps the
** DRAM refreshed (the board has no refresh hardware: a timer interrupt
** does it), disables the watchdog reset, and calls ds200_init() and then
** main().  When main() returns, the board restarts and loads again.
**
*/

#ifndef DS200_DS200_H
#define DS200_DS200_H

#include <stddef.h>

#include "hw.h"
#include "param.h"

/* Startup and board control */

void ds200_init(void);
void ds200_restart(void) __attribute__((noreturn));
void ds200_halt(void) __attribute__((noreturn));
unsigned long ds200_ram_size(void);
unsigned char *ds200_param_block(void);
int ds200_is_router(void);
int ds200_has_modem_control(void);

/* The config latch, through a shadow copy (the latch is write only) */

void ds200_latch_write(unsigned char);
void ds200_latch_set(unsigned char);
void ds200_latch_clear(unsigned char);
unsigned char ds200_latch_get(void);

/* The self-test LED signal (DUART3 OP3) and the network LED */

void ds200_led(int);
void ds200_network_led(int);

/* Interrupt level: returns the previous status register */

unsigned short ds200_ipl(int);
void ds200_ipl_restore(unsigned short);

/* Time: ds200_ticks counts the 100 Hz system tick */

extern volatile unsigned long ds200_ticks;
void ds200_delay_ticks(unsigned long);

/* Serial ports, polled */

void ds200_port_init(int, int, unsigned char, unsigned char);
int ds200_port_ready(int);
int ds200_port_getc(int);
void ds200_port_putc(int, int);

/* The console: a serial port, port 1 unless set otherwise */

extern int ds200_console_port;
void ds200_putc(int);
void ds200_puts(const char *);
int ds200_getc(void);
int ds200_kbhit(void);
void ds200_printf(const char *, ...);

/* Nonvolatile RAM and the Ethernet address */

unsigned char ds200_nvram_read(int);
int ds200_nvram_write(int, unsigned char);
void ds200_ethernet_address(unsigned char *);

/* Exceptions: installs a handler for a vector number */

typedef void (*ds200_handler)(void);
void ds200_set_vector(int, ds200_handler);

/*
** Ethernet, through the Am7990 LANCE, polled.  Frames are given and
** returned whole, from the destination address to the end of the data,
** without the FCS, which the LANCE adds and checks.  Received frames wait
** in a ring of buffers until they are read; a frame that arrives when the
** ring is full is lost (counted in rx_missed).
*/

#define DS200_ETH_ADDRESS_LENGTH 6
#define DS200_ETH_HEADER_LENGTH 14	/* destination, source, type */
#define DS200_ETH_MIN_LENGTH    60	/* shorter frames are padded */
#define DS200_ETH_MAX_LENGTH    1514
#define DS200_ETH_MULTICAST_MAX 16	/* multicast addresses to receive */

/* ds200_eth_init() and ds200_eth_set_mode() flags */
#define DS200_ETH_PROMISCUOUS   0x01	/* receive every frame */
#define DS200_ETH_ALL_MULTICAST 0x02	/* receive every multicast frame */

struct ds200_eth_statistics
{
  unsigned long rx_frames, rx_bytes, rx_crc, rx_framing, rx_overflow,
    rx_buffer, rx_missed, rx_filtered;
  unsigned long tx_frames, tx_bytes, tx_deferred, tx_one_collision,
    tx_more_collisions, tx_retry, tx_late_collision, tx_carrier,
    tx_underflow, tx_buffer, tx_timeout;
  unsigned long heartbeat, babble, memory_errors, restarts;
};

int ds200_eth_init(const unsigned char *, unsigned int);
void ds200_eth_stop(void);
int ds200_eth_set_mode(unsigned int);
void ds200_eth_address(unsigned char *);
int ds200_eth_add_multicast(const unsigned char *);
int ds200_eth_remove_multicast(const unsigned char *);
int ds200_eth_send(const void *, int);
int ds200_eth_poll(void);
int ds200_eth_peek(const unsigned char **);
void ds200_eth_release(void);
int ds200_eth_receive(void *, int);
void ds200_eth_header(unsigned char *, const unsigned char *, unsigned int);
unsigned int ds200_eth_type(const unsigned char *);
const struct ds200_eth_statistics *ds200_eth_statistics(void);
void ds200_eth_clear_statistics(void);

/*
** The memory functions that GCC may call even in freestanding code, for
** structure copies and loops it recognizes.  There is no other C
** library; <stddef.h>, <stdarg.h> and the other headers of GCC itself
** can be used.
*/

void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);

#endif
