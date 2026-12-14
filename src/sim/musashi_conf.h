/*
**
**  musashi_conf.h - the configuration of the Musashi 68000 core
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** Musashi includes this file in place of its own m68kconf.h when it is
** compiled with -DMUSASHI_CNF='"musashi_conf.h"'.  The options set here
** are those the DECserver 200 needs: interrupts are acknowledged through
** a callback (the board's encoder supplies every vector; VPA is never
** asserted), the trace bit is honored (the ROM debugger single steps),
** address errors are taken as on a 68000, instruction fetches are told
** apart from data reads (for the bus timing), and an instruction hook
** serves the bus timing and the trace option.  The callbacks are installed by cpu.c.  m68kconf.h
** supplies the defaults of everything else.
**
*/

#ifndef DS200SIM_MUSASHI_CONF_H
#define DS200SIM_MUSASHI_CONF_H

#define M68K_EMULATE_010                M68K_OPT_OFF
#define M68K_EMULATE_EC020              M68K_OPT_OFF
#define M68K_EMULATE_020                M68K_OPT_OFF
#define M68K_EMULATE_030                M68K_OPT_OFF
#define M68K_EMULATE_040                M68K_OPT_OFF
#define M68K_EMULATE_PMMU               M68K_OPT_OFF

#define M68K_EMULATE_INT_ACK            M68K_OPT_ON

#define M68K_EMULATE_TRACE              M68K_OPT_ON
#define M68K_EMULATE_ADDRESS_ERROR      M68K_OPT_ON

#define M68K_SEPARATE_READS             M68K_OPT_ON
#define M68K_INSTRUCTION_HOOK           M68K_OPT_ON

#include "m68kconf.h"

#endif
