/*
**
**  sim.h - ds200sim, the DECserver 200 simulator: shared declarations
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The simulator is built of one module per device of the main board.
** Simulated time is the master clock: it is counted in 68000 clock
** cycles at 10 MHz from power-up, and every device is advanced to the
** current time before the CPU touches it and after each slice of
** instructions.  This header declares what the modules share.
**
*/

#ifndef DS200SIM_SIM_H
#define DS200SIM_SIM_H

#include <stdint.h>
#include <stdio.h>

/* Clocks */
#define SIM_CPU_HZ              10000000
#define SIM_X1_HZ               3686400
#define SIM_TIMER_CLK_HZ        1843200

/* Memory map */
#define SIM_RAM_MAX             0x80000
#define SIM_ROM_BASE            0x180000
#define SIM_ROM_SIZE            0x8000
#define SIM_NVRAM_SIZE          2048
#define SIM_PROM_SIZE           32

/* Interrupt levels and their sources */
#define IRQ_LEVEL_TX            1
#define IRQ_LEVEL_TICK          2
#define IRQ_LEVEL_LANCE         3
#define IRQ_LEVEL_MODEM         4
#define IRQ_LEVEL_RX            5
#define IRQ_LEVEL_REFRESH       6
#define IRQ_LEVEL_PARITY        7
#define IRQ_SRC_DSR             0
#define IRQ_SRC_DCD             1
#define IRQ_SRC_RI              2
#define IRQ_SRC_CTS             3
#define IRQ_SRC_SMI             4
#define IRQ_SRC_TICK            7
#define IRQ_SRC_LANCE           7
#define IRQ_SRC_REFRESH         7
#define IRQ_SRC_PARITY          7

/* Config latch bits */
#define LATCH_LED_SEL0          0x01
#define LATCH_LED_SEL1          0x02
#define LATCH_RESET_DIS         0x04
#define LATCH_WARM_STRT_CLR     0x08
#define LATCH_NORMAL            0x10
#define LATCH_SET_LED           0x20
#define LATCH_PARITY_ENA        0x40
#define LATCH_DUART_RUN         0x80

/* Serial line backends */
#define LINE_NONE               0
#define LINE_STDIO              1
#define LINE_TCP                2
#define LINE_PTY                3
#define LINE_LOOPBACK           4
#define LINE_SERIAL             5

/* The modem inputs of a port, for line_signal() */
#define LINE_SIG_CTS            0
#define LINE_SIG_DSR            1
#define LINE_SIG_DCD            2
#define LINE_SIG_RI             3

/* Character formats, for line_format() */
#define LINE_PARITY_NONE        0
#define LINE_PARITY_EVEN        1
#define LINE_PARITY_ODD         2
#define LINE_PARITY_MARK        3
#define LINE_PARITY_SPACE       4

/*
** line_rx_get() returns LINE_RX_BREAK for a break received on a serial
** device, and a character the device received with a framing or parity
** error with LINE_RX_ERROR added
*/
#define LINE_RX_BREAK           0x100
#define LINE_RX_ERROR           0x200

/* Network backends */
#define NET_NONE                0
#define NET_MOP                 1
#define NET_TAP                 2
#define NET_ETH                 3

/* Injected faults */
#define FAULT_PROM_CHECKSUM     0x01
#define FAULT_ROM_CRC           0x02
#define FAULT_NO_TRANSCEIVER    0x04
#define FAULT_NO_HEARTBEAT      0x08
#define FAULT_TICK_TIMER        0x10
#define FAULT_NVRAM_CHECKSUM    0x20

/* Exit statuses */
#define EXIT_SIM_OK             0
#define EXIT_SIM_USAGE          1
#define EXIT_SIM_ERROR          2
#define EXIT_SIM_HALTED         3

/* The largest Ethernet frame, with its FCS */
#define NET_FRAME_MAX           1518

struct sim_line_spec
{
  int kind, tcp_port, local;
  char *device;
};

struct sim_config
{
  char *rom_even, *rom_odd, *nvram_path, *load_path, *tap_name;
  char *trace_path, *log_path, *config_path;
  int memory_kb, router, dec423, mfg_mode, reset_switch, verbose;
  int network, realtime, leds, heartbeat, console, faults, exit_on_halt;
  int modem_signals, noise;
  unsigned char ethernet[6];
  struct sim_line_spec ports[8];
  uint64_t max_cycles, trace_from;
};

extern struct sim_config sim_cfg;
extern FILE *sim_log;

/* main.c */
void sim_message(const char *, ...);
void sim_verbose(const char *, ...);
void sim_quit(int);

/* cpu.c */
int cpu_init(void);
void cpu_power_up(void);
uint64_t cpu_now(void);
int cpu_run_slice(int);
void cpu_bus_error(void);
void cpu_bus_error_request(void);
void cpu_end_slice(void);
void cpu_set_ram_enable(int);
void cpu_set_parity_invert(int, int);
void cpu_parity_clear(void);
int cpu_parity_pending(void);
unsigned int cpu_dma_read_16(uint32_t);
void cpu_dma_write_16(uint32_t, unsigned int);
uint32_t cpu_pc(void);
uint32_t cpu_peek_32(uint32_t);
int cpu_trace_open(const char *);
void cpu_trace_close(void);

/* interrupts.c */
void irq_reset(void);
void irq_set(int, int, int);
void irq_update(void);
int irq_acknowledge(int);
int irq_level(void);

/* board.c */
void board_init(void);
void board_power_up(void);
void board_sync(void);
void board_sync_to(uint64_t);
int board_duart_inputs(int);
void board_duart_outputs(int, unsigned int, unsigned int);
int board_cts(int);
int board_test_mode(void);

/* latch.c */
void latch_power_up(void);
void latch_write(unsigned int);
unsigned int latch_value(void);
void latch_warm_clear(void);
void watchdog_input(int);
int watchdog_warm_start(void);
void led_update(void);
void led_report(int);
void led_network_pulse(void);

/* duart.c */
void duart_init(void);
void duart_reset(int);
void duart_hold_reset(int);
unsigned int duart_read(int, int);
void duart_write(int, int, unsigned int);
void duart_advance(uint64_t);
void duart_ip2_edge(int);
void duart_inputs_changed(int);
unsigned int duart_output_pins(int);

/* eeprom.c */
int eeprom_init(const char *);
unsigned int eeprom_read(int);
void eeprom_write(int, unsigned int);
void eeprom_arm(void);
int eeprom_armed(void);
int eeprom_fresh(void);
void eeprom_close(void);
void eeprom_report_errlog(void);

/* prom.c */
void prom_init(const unsigned char *, int);
unsigned int prom_read(int);

/* gatearray.c */
void gatearray_init(int);
void gatearray_reset(void);
unsigned int gatearray_read(int);
void gatearray_write(int, unsigned int);
void gatearray_inputs_changed(void);

/* lance.c */
void lance_init(void);
void lance_reset(void);
unsigned int lance_read(int);
void lance_write(int, unsigned int);
void lance_advance(uint64_t);
void lance_receive(const unsigned char *, int);

/* network.c */
int net_init(int, const char *, const char *);
void net_transmit(const unsigned char *, int);
void net_advance(uint64_t);
void net_poll(void);
void net_deliver(const unsigned char *, int, uint64_t);
void net_close(void);

/* mop.c */
int mop_init(const char *);
void mop_frame(const unsigned char *, int);
void mop_report(void);

/* line.c */
int line_parse(const char *, struct sim_line_spec *);
int line_open(int, const struct sim_line_spec *);
void line_poll(void);
int line_rx_ready(int);
int line_rx_get(int);
void line_tx_put(int, int);
int line_tx_busy(int);
int line_signal(int, int);
int line_loopback(int);
void line_format(int, int, int, int, int, int);
void line_break(int, int);
void line_set_rts(int, int);
void line_set_dtr(int, int);
void line_close_all(void);

#endif
