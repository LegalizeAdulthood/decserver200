/*
**
**  hw.h - DECserver 200 hardware definitions
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** Addresses, registers and bits of the DECserver 200 main board
** (54-18034), from the disassembled firmware and the engineering
** drawings MP01827 and MP01828.  See docs/hardware.md.  Names in
** comments such as RAM_ENA_L are the signal names of the drawings.
**
*/

#ifndef DS200_HW_H
#define DS200_HW_H

/* Register access */

#define DS200_REG8(a)           (*(volatile unsigned char *)(a))
#define DS200_REG16(a)          (*(volatile unsigned short *)(a))

/* Memory map */

#define DS200_RAM_BASE          0x000000
#define DS200_RAM_BANK_SIZE     0x20000	/* four banks of 128 KB */
#define DS200_NVRAM_BASE        0x080001	/* 2816A EEPROM, odd bytes */
#define DS200_NVRAM_SIZE        2048
#define DS200_IO_BASE           0x100000
#define DS200_ROM_BASE          0x180000	/* boot ROM, 32 KB */
#define DS200_ROM_SIZE          0x8000
#define DS200_ENET_PROM_BASE    0x1c0001	/* 82S123, odd bytes */

/* Byte n of the EEPROM, or of the Ethernet address PROM */
#define DS200_NVRAM(n)          DS200_REG8(DS200_NVRAM_BASE + 2 * (n))
#define DS200_ENET_PROM(n)      DS200_REG8(DS200_ENET_PROM_BASE + 2 * (n))

/*
** MC68681 (2681) DUARTs.  DUART n (0-3) is at 0x100001 + 0x20 * n, with
** register r at base + 2 * r.  Serial port p (1-8) is DUART (p - 1) / 2,
** channel A for odd p.
*/

#define DS200_DUART_BASE(n)     (0x100001 + 0x20 * (n))
#define DS200_DUART(n, r)       DS200_REG8(DS200_DUART_BASE(n) + 2 * (r))

/* DUART registers (read / write) */
#define DUART_MRA               0	/* mode register 1/2 A */
#define DUART_SRA               1	/* status A / clock select A */
#define DUART_CSRA              1
#define DUART_CRA               2	/* command A (write) */
#define DUART_RBA               3	/* receive / transmit buffer A */
#define DUART_TBA               3
#define DUART_IPCR              4	/* input port change */
#define DUART_ACR               4	/* auxiliary control (write) */
#define DUART_ISR               5	/* interrupt status */
#define DUART_IMR               5	/* interrupt mask (write) */
#define DUART_CUR               6	/* counter upper / timer preset upper */
#define DUART_CTUR              6
#define DUART_CLR               7	/* counter lower / timer preset lower */
#define DUART_CTLR              7
#define DUART_MRB               8
#define DUART_SRB               9
#define DUART_CSRB              9
#define DUART_CRB               10
#define DUART_RBB               11
#define DUART_TBB               11
#define DUART_IVR               12	/* not used on this board */
#define DUART_IP                13	/* input port */
#define DUART_OPCR              13	/* output port configuration (write) */
#define DUART_STARTC            14	/* start counter command (read) */
#define DUART_SOPBC             14	/* set output port bits (write) */
#define DUART_STOPC             15	/* stop counter command (read) */
#define DUART_ROPBC             15	/* reset output port bits (write) */

/* Channel registers of port p (1-8): MR, SR/CSR, CR, RB/TB */
#define DS200_PORT_BASE(p)      (0x100001 + 0x10 * ((p) - 1))
#define DS200_PORT_MR(p)        DS200_REG8(DS200_PORT_BASE(p))
#define DS200_PORT_SR(p)        DS200_REG8(DS200_PORT_BASE(p) + 2)
#define DS200_PORT_CSR(p)       DS200_REG8(DS200_PORT_BASE(p) + 2)
#define DS200_PORT_CR(p)        DS200_REG8(DS200_PORT_BASE(p) + 4)
#define DS200_PORT_DATA(p)      DS200_REG8(DS200_PORT_BASE(p) + 6)
#define DS200_PORT_DUART(p)     (((p) - 1) / 2)

/* Status register bits */
#define DUART_SR_RXRDY          0x01
#define DUART_SR_FFULL          0x02
#define DUART_SR_TXRDY          0x04
#define DUART_SR_TXEMT          0x08
#define DUART_SR_OVERRUN        0x10
#define DUART_SR_PARITY         0x20
#define DUART_SR_FRAMING        0x40
#define DUART_SR_BREAK          0x80

/* Command register values */
#define DUART_CR_RX_ENABLE      0x01
#define DUART_CR_RX_DISABLE     0x02
#define DUART_CR_TX_ENABLE      0x04
#define DUART_CR_TX_DISABLE     0x08
#define DUART_CR_RESET_MR       0x10
#define DUART_CR_RESET_RX       0x20
#define DUART_CR_RESET_TX       0x30
#define DUART_CR_RESET_ERROR    0x40
#define DUART_CR_RESET_BREAK    0x50
#define DUART_CR_START_BREAK    0x60
#define DUART_CR_STOP_BREAK     0x70

/* Mode register 1 */
#define DUART_MR1_BITS5         0x00
#define DUART_MR1_BITS6         0x01
#define DUART_MR1_BITS7         0x02
#define DUART_MR1_BITS8         0x03
#define DUART_MR1_PARITY_EVEN   0x00
#define DUART_MR1_PARITY_ODD    0x04
#define DUART_MR1_PARITY_FORCE  0x08
#define DUART_MR1_PARITY_NONE   0x10

/* Mode register 2 */
#define DUART_MR2_STOP1         0x07
#define DUART_MR2_STOP2         0x0f
#define DUART_MR2_CTS_TX        0x10	/* the firmware leaves this off */
#define DUART_MR2_LOCAL_LOOP    0x80
#define DUART_MR2_AUTO_ECHO     0x40

/* Auxiliary control register */
#define DUART_ACR_BRG_SET2      0x80
#define DUART_ACR_TIMER_IP2     0x40	/* timer mode, clocked from IP2 */
#define DUART_ACR_IP1_CHANGE    0x02
#define DUART_ACR_IP0_CHANGE    0x01

/* Output port configuration register */
#define DUART_OPCR_OP3_TIMER    0x04	/* OP3 is the counter/timer output */
#define DUART_OPCR_OP4_7_INT    0xf0	/* OP4-OP7 are RxRDY/TxRDY */

/* Interrupt mask/status: only the input port change is used */
#define DUART_IMR_IP_CHANGE     0x80

/*
** Clock select codes of baud rate generator set 2 (ACR bit 7 set); the
** value for CSR is the code in both nibbles (receive, transmit).
*/

#define DUART_BAUD_75           0x0
#define DUART_BAUD_110          0x1
#define DUART_BAUD_134          0x2
#define DUART_BAUD_150          0x3
#define DUART_BAUD_300          0x4
#define DUART_BAUD_600          0x5
#define DUART_BAUD_1200         0x6
#define DUART_BAUD_2000         0x7
#define DUART_BAUD_2400         0x8
#define DUART_BAUD_4800         0x9
#define DUART_BAUD_1800         0xa
#define DUART_BAUD_9600         0xb
#define DUART_BAUD_19200        0xc
#define DUART_CSR(code)         ((unsigned char)((code) << 4 | (code)))

/*
** DUART output and input port pins.  OP pins are the complement of the
** output port register: setting a bit with SOPBC drives the pin low.
*/

#define DUART_OP_RTSA           0x01	/* OP0: RTS of channel A */
#define DUART_OP_RTSB           0x02	/* OP1: RTS of channel B */
#define DUART_OP_2              0x04
#define DUART_OP_3              0x08
#define DUART_IP_CTSA           0x01	/* IP0: CTS of channel A, active low */
#define DUART_IP_CTSB           0x02	/* IP1: CTS of channel B, active low */
#define DUART_IP_4              0x10
#define DUART_IP_5              0x20
#define DUART_IP_6              0x40

/* DUART 0 */
#define DUART0_OP2_SET_HBT_PAR  DUART_OP_2	/* force bad parity, high byte */
#define DUART0_OP3_REFRESH_TIM  DUART_OP_3	/* refresh timer output */
#define DUART0_IP4_RESET_SW     DUART_IP_4	/* reset switch, low = pressed */
#define DUART0_IP5_WRT_ENA      DUART_IP_5	/* low = EEPROM write armed */
#define DUART0_IP6_WARM_START   DUART_IP_6	/* low = watchdog tripped */

/* DUART 1 */
#define DUART1_OP2_EEPROM_WRT   DUART_OP_2	/* rising pin edge arms a write */
#define DUART1_OP3_GENERAL_TIM  DUART_OP_3	/* system tick timer output */
#define DUART1_IP4_SERVER       DUART_IP_4	/* high = DECserver, low = router */
#define DUART1_IP5_RS232        DUART_IP_5	/* high = RS-232 with modem control */
#define DUART1_IP6_NOT_512K     DUART_IP_6	/* low = 512 KB (jumper W1) */

/* DUART 2 */
#define DUART2_OP2_SET_LBT_PAR  DUART_OP_2	/* force bad parity, low byte */
#define DUART2_OP3_WATCH_DOG    DUART_OP_3	/* watchdog timer output */
#define DUART2_IP4_MFG_MODE     DUART_IP_4	/* low = manufacturing mode */
#define DUART2_IP5_LOG_PRES     DUART_IP_5	/* DEC423 builds only */
#define DUART2_IP6_NOT_384K     DUART_IP_6	/* low = 384 KB (jumper W2) */

/* DUART 3 */
#define DUART3_OP2_DRAM_ENA     DUART_OP_2	/* set = RAM at address 0 */
#define DUART3_OP3_LED          DUART_OP_3	/* set = self-test LED signal low */

/* DUART counter/timer clock on IP2 of DUARTs 0 and 1 (TIMER_CLK_H) */
#define DS200_TIMER_CLOCK       1843200

/* Am7990 LANCE */

#define DS200_LANCE_RDP         DS200_REG16(0x100080)
#define DS200_LANCE_RAP         DS200_REG16(0x100082)

#define LANCE_CSR0              0
#define LANCE_CSR1              1	/* init block address, bits 15-0 */
#define LANCE_CSR2              2	/* init block address, bits 23-16 */
#define LANCE_CSR3              3

#define LANCE_CSR0_ERR          0x8000
#define LANCE_CSR0_BABL         0x4000
#define LANCE_CSR0_CERR         0x2000
#define LANCE_CSR0_MISS         0x1000
#define LANCE_CSR0_MERR         0x0800
#define LANCE_CSR0_RINT         0x0400
#define LANCE_CSR0_TINT         0x0200
#define LANCE_CSR0_IDON         0x0100
#define LANCE_CSR0_INTR         0x0080
#define LANCE_CSR0_INEA         0x0040
#define LANCE_CSR0_RXON         0x0020
#define LANCE_CSR0_TXON         0x0010
#define LANCE_CSR0_TDMD         0x0008
#define LANCE_CSR0_STOP         0x0004
#define LANCE_CSR0_STRT         0x0002
#define LANCE_CSR0_INIT         0x0001

#define LANCE_CSR3_BSWP         0x0004	/* the firmware always sets it */
#define LANCE_CSR3_ACON         0x0002
#define LANCE_CSR3_BCON         0x0001

#define LANCE_MODE_PROM         0x8000	/* promiscuous */
#define LANCE_MODE_INTL         0x0040	/* internal loopback */
#define LANCE_MODE_DRTY         0x0020	/* disable retry */
#define LANCE_MODE_COLL         0x0010	/* force collision */
#define LANCE_MODE_DTCR         0x0008	/* disable transmit CRC */
#define LANCE_MODE_LOOP         0x0004	/* loopback */
#define LANCE_MODE_DTX          0x0002
#define LANCE_MODE_DRX          0x0001

/* Descriptor ring entry flags (the high byte of the second word) */
#define LANCE_DESC_OWN          0x80
#define LANCE_DESC_ERR          0x40
#define LANCE_RX_FRAM           0x20
#define LANCE_RX_OFLO           0x10
#define LANCE_RX_CRC            0x08
#define LANCE_RX_BUFF           0x04
#define LANCE_TX_MORE           0x10
#define LANCE_TX_ONE            0x08
#define LANCE_TX_DEF            0x04
#define LANCE_DESC_STP          0x02
#define LANCE_DESC_ENP          0x01

/* Transmit descriptor errors (message_count, TMD3) */
#define LANCE_TMD3_BUFF         0x8000	/* buffer error: no ENP in time */
#define LANCE_TMD3_UFLO         0x4000	/* underflow: data late from RAM */
#define LANCE_TMD3_LCOL         0x1000	/* late collision */
#define LANCE_TMD3_LCAR         0x0800	/* loss of carrier */
#define LANCE_TMD3_RTRY         0x0400	/* 16 attempts failed */
#define LANCE_TMD3_TDR          0x03ff	/* time domain reflectometry */
#define LANCE_RMD3_MCNT         0x0fff	/* received length, FCS included */

/*
** The LANCE reaches RAM by DMA with address lines A0-A20 only, and the
** descriptors and init block are read as 16-bit words, so they need no
** byte swapping on the 68000.  With CSR3 BSWP set, frame data is in
** memory in network byte order.  The station address in the init block
** is stored as three little-endian words: swap each pair of bytes.
*/

struct lance_init_block
{
  unsigned short mode;
  unsigned char padr[6];	/* station address, pairs swapped */
  unsigned short ladrf[4];	/* logical address filter */
  unsigned short rdra_low;	/* receive ring address 15-0 */
  unsigned short rlen_rdra_high;	/* log2(entries) << 13 | address 23-16 */
  unsigned short tdra_low;
  unsigned short tlen_tdra_high;
};

struct lance_descriptor
{
  unsigned short address_low;
  unsigned char flags;
  unsigned char address_high;
  short byte_count;		/* the negative of the buffer size */
  unsigned short message_count;	/* receive length, or transmit errors */
};

/* The DC7053B modem gate array: one bit per port, bit p-1 = port p */

#define DS200_MODEM_DTR         DS200_REG8(0x1000a1)	/* out, DB25 pin 20 */
#define DS200_MODEM_DSRS        DS200_REG8(0x1000a3)	/* out, DB25 pin 23 */
#define DS200_MODEM_DSR         DS200_REG8(0x1000a5)	/* in, DB25 pin 6 */
#define DS200_MODEM_DCD         DS200_REG8(0x1000a7)	/* in, DB25 pin 8 */
#define DS200_MODEM_RI          DS200_REG8(0x1000a9)	/* in, DB25 pin 22 */
#define DS200_MODEM_SMI         DS200_REG8(0x1000ab)	/* in, DB25 pin 12 */

/* The config latch (74LS273, write only) */

#define DS200_CONFIG_LATCH      DS200_REG8(0x1000c1)

#define LATCH_LED_SEL0          0x01	/* front panel LED selection */
#define LATCH_LED_SEL1          0x02
#define LATCH_RESET_DIS         0x04	/* the watchdog does not reset */
#define LATCH_WARM_STRT_CLR     0x08	/* rising edge re-arms the watchdog */
#define LATCH_NORMAL            0x10	/* clear = modem/CTS loopback test */
#define LATCH_SET_LED           0x20	/* network LED on */
#define LATCH_PARITY_ENABLE     0x40	/* RAM parity checking */

/*
** Interrupt and exception vectors (vector numbers; the address is 4
** times the number).  The board makes 0x40 + 8 * level + source.
*/

#define DS200_VEC_BUS_ERROR     2	/* also a watchdog timeout */
#define DS200_VEC_ADDRESS_ERROR 3
#define DS200_VEC_ILLEGAL       4
#define DS200_VEC_TRACE         9
#define DS200_VEC_SPURIOUS      24
#define DS200_VEC_TRAP0         32
#define DS200_VEC_TX(p)         (0x48 + (p) - 1)	/* level 1 */
#define DS200_VEC_GENERAL_TIM   0x57	/* level 2 */
#define DS200_VEC_LANCE         0x5f	/* level 3 */
#define DS200_VEC_DSR           0x60	/* level 4 */
#define DS200_VEC_DCD           0x61
#define DS200_VEC_RI            0x62
#define DS200_VEC_CTS           0x63
#define DS200_VEC_SMI           0x64
#define DS200_VEC_RX(p)         (0x68 + (p) - 1)	/* level 5 */
#define DS200_VEC_REFRESH_TIM   0x77	/* level 6 */
#define DS200_VEC_PARITY        0x7f	/* level 7 */

#endif
