/*
**
**  crt0.S - startup code for programs loaded by the DECserver 200 boot ROM
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The boot ROM jumps here (0x1600, the transfer address in the image
** header) in supervisor mode, at interrupt level 0, on its own stack, with
** its own interrupt handlers still installed and running: the DUART0
** timer refreshing the DRAM, the DUART1 timer counting ticks in the ROM's
** RAM variables at 0x400-0x72f, and the console port.  So the first thing
** to do is to mask interrupts and take over every vector.
**
** The board has no DRAM refresh hardware.  The DUART0 counter/timer
** interrupts at level 6 (vector 0x77) about every 3.8 ms, and the
** handler reads 256 consecutive words, which strobes every DRAM row (the
** row address is A1-A8).  Interrupt level 6 must therefore never stay
** masked for more than a millisecond or two.
**
*/

#define DUART0_STARTC	0x10001d
#define DUART1_STARTC	0x10003d
#define DUART_IPCR(n)	(0x100009 + 0x20 * (n))
#define MODEM_DSR	0x1000a5
#define MODEM_DCD	0x1000a7
#define MODEM_RI	0x1000a9
#define MODEM_SMI	0x1000ab

	.section .text.start,"ax"
	.globl	_start

/* Entry from the boot ROM */
_start:
	move.w	#0x2700,%sr
	lea	__stack_top,%sp

/* Every vector from 2 to 255 goes to its own stub in _vector_stubs. */
	lea	_vector_stubs+8,%a1
	movea.w	#8,%a0
	move.w	#253,%d0
1:
	move.l	%a1,(%a0)+
	addq.l	#4,%a1
	dbra	%d0,1b

/* The handlers of the timers and the modem status interrupts */
	move.l	#_refresh_isr,(0x77*4).w
	move.l	#_tick_isr,(0x57*4).w
	move.l	#_modem_dsr_isr,(0x60*4).w
	move.l	#_modem_dcd_isr,(0x61*4).w
	move.l	#_modem_ri_isr,(0x62*4).w
	move.l	#_cts_isr,(0x63*4).w
	move.l	#_modem_smi_isr,(0x64*4).w

/* Let the refresh run (the ROM left the DUART0 timer going). */
	move.w	#0x2500,%sr

/* Clear the BSS. */
	lea	__bss_start,%a0
	lea	__bss_end,%a1
2:
	cmpa.l	%a1,%a0
	bcc.s	3f
	clr.l	(%a0)+
	bra.s	2b
3:
	jsr	ds200_init
	move.w	#0x2000,%sr
	jsr	main
	jsr	ds200_restart

/*
** DRAM refresh, vector 0x77, level 6.  Restarting the timer also makes
** OP3, which requests the interrupt, inactive until the next count.
*/
	.text
	.globl	_refresh_isr
_refresh_isr:
	movem.l	%d0/%a0,-(%sp)
	tst.b	DUART0_STARTC
	suba.l	%a0,%a0
	move.w	#255,%d0
4:
	tst.w	(%a0)+
	dbra	%d0,4b
	movem.l	(%sp)+,%d0/%a0
	rte

/* The system tick, vector 0x57, level 2, 100 Hz */
	.globl	_tick_isr
_tick_isr:
	tst.b	DUART1_STARTC
	addq.l	#1,ds200_ticks
	rte

/*
** Modem status changes, level 4.  The DC7053B gate array is cleared by
** reading the register twice (as the original firmware does).
*/
_modem_dsr_isr:
	tst.b	MODEM_DSR
	tst.b	MODEM_DSR
	rte

_modem_dcd_isr:
	tst.b	MODEM_DCD
	tst.b	MODEM_DCD
	rte

_modem_ri_isr:
	tst.b	MODEM_RI
	tst.b	MODEM_RI
	rte

_modem_smi_isr:
	tst.b	MODEM_SMI
	tst.b	MODEM_SMI
	rte

/* CTS change (DUART input port change): reading IPCR clears it. */
_cts_isr:
	tst.b	DUART_IPCR(0)
	tst.b	DUART_IPCR(1)
	tst.b	DUART_IPCR(2)
	tst.b	DUART_IPCR(3)
	rte

/*
** One stub per vector: "bsr.w" leaves the stub's address + 4 on the
** stack, from which the common code computes the vector number and
** calls ds200_exception(vector, frame), which does not return.
** ds200_set_vector() replaces the vector itself, not the stub.
*/
	.globl	_vector_stubs
_vector_stubs:
	.rept	256
	bsr.w	_exception_common
	.endr

_exception_common:
	move.w	#0x2500,%sr
	move.l	(%sp)+,%d0
	sub.l	#_vector_stubs+4,%d0
	lsr.l	#2,%d0
	move.l	%sp,-(%sp)
	move.l	%d0,-(%sp)
	jsr	ds200_exception
5:
	bra.s	5b
