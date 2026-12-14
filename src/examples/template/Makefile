#
#  Makefile - a DECserver 200 program
#
# Copyright (c) 2026 Large Scale Systems Museum
# By Dave McGuire <mcguire@lssmuseum.org>
#
# A starting point for a program that a DECserver 200 loads over the
# Ethernet with MOP in place of its own software.  Copy this directory
# anywhere, set NAME and SOURCES, and type "make".  DS200 is where the
# board support library and mksys come from: either an installed SDK
# ("make install" in the project tree puts one in /usr/local/ds200sim and
# this Makefile's copy there points to it), or the DECserver 200 project
# tree itself.  The result is $(NAME).SYS, which a MOP load host serves
# like PR0801ENG.SYS.
#
#   make            build $(NAME).SYS
#   make run        run it in the simulator, with its built-in load host
#                   (SIMFLAGS adds simulator options)
#   make clean      remove what make built
#
# A 68000 cross compiler from GCC is needed (CROSS is its prefix).  With
# the project tree, the host's C compiler is needed as well, for
# build/mksys, which is made there if it is not there yet.
#

# The program: the image's name (up to six letters and digits; the unit
# asks for it by the "software" server parameter) and its C sources.
NAME = MYPROG
SOURCES = main.c

# Where the SDK is: an installed one, or the project tree (the default
# works inside it).
DS200 ?= ../../..

CROSS ?= m68k-elf-
CC = $(CROSS)gcc
AR = $(CROSS)ar
OBJCOPY = $(CROSS)objcopy

BUILD = build
IMAGES = $(DS200)/images

# An installed SDK has the library ready-made in lib/; in the project
# tree, the library is built here from its sources, so that the tree
# itself is left as it is.
ifneq ($(wildcard $(DS200)/lib/libds200.a),)
SDK_INCLUDE = $(DS200)/include
SDK_LDSCRIPT = $(DS200)/lib/ds200.ld
SDK_LIB = $(DS200)/lib/libds200.a
CRT0 = $(DS200)/lib/crt0.o
MKSYS = $(DS200)/bin/mksys
SIM ?= ds200sim
else
SDK = $(DS200)/src/sdk
SDK_INCLUDE = $(SDK)/include
SDK_LDSCRIPT = $(SDK)/ds200.ld
SDK_OBJS = $(BUILD)/sdk/board.o $(BUILD)/sdk/console.o $(BUILD)/sdk/ethernet.o $(BUILD)/sdk/memory.o
SDK_LIB = $(BUILD)/sdk/libds200.a
CRT0 = $(BUILD)/sdk/crt0.o
MKSYS = $(DS200)/build/mksys
SIM = $(DS200)/build/ds200sim
endif

# CFLAGS may be overridden; the 68000 and freestanding options are always
# used.
CFLAGS ?= -Os
ARCH_CFLAGS = -m68000 -ffreestanding -fno-common -std=gnu11 -Wall -Wextra -Wpedantic -Wno-unused-parameter -I$(SDK_INCLUDE)
ARCH_LDFLAGS = -m68000 -nostartfiles -nostdlib -T $(SDK_LDSCRIPT)

OBJS = $(SOURCES:%.c=$(BUILD)/%.o)
HEADERS = $(wildcard *.h) $(wildcard $(SDK_INCLUDE)/ds200/*.h)

all: $(NAME).SYS

$(BUILD) $(BUILD)/sdk:
	mkdir -p $@

$(BUILD)/%.o: %.c $(HEADERS) | $(BUILD)
	$(CC) $(ARCH_CFLAGS) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

# The program is linked at 0x1600, and mksys puts the image
# header of PR0801ENG.SYS in front of it.
$(NAME).SYS: $(CRT0) $(OBJS) $(SDK_LIB) $(SDK_LDSCRIPT) $(MKSYS)
	$(CC) $(ARCH_LDFLAGS) $(LDFLAGS) -Wl,-Map,$(BUILD)/program.map -o $(BUILD)/program.elf $(CRT0) $(OBJS) $(SDK_LIB) -lgcc
	$(OBJCOPY) -O binary $(BUILD)/program.elf $(BUILD)/program.bin
	$(MKSYS) -n $(NAME) $(BUILD)/program.bin $@

ifdef SDK
$(BUILD)/sdk/%.o: $(SDK)/%.c $(HEADERS) | $(BUILD)/sdk
	$(CC) $(ARCH_CFLAGS) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(CRT0): $(SDK)/crt0.S | $(BUILD)/sdk
	$(CC) $(ARCH_CFLAGS) $(CPPFLAGS) -c -o $@ $<

$(SDK_LIB): $(SDK_OBJS)
	rm -f $@
	$(AR) rcs $@ $(SDK_OBJS)

$(MKSYS):
	$(MAKE) -C $(DS200) build/mksys
endif

# The simulator is the installed ds200sim, or the one built by "make" in
# the project tree.  It reads the image when it starts, so run it again
# after rebuilding.  SIMFLAGS adds simulator options, for example
# SIMFLAGS=--realtime or SIMFLAGS="--port 2=tcp:2302".  CTRL-] then q
# leaves it.
SIMFLAGS ?=

run: $(NAME).SYS | $(BUILD)
	$(SIM) --rom-even $(IMAGES)/273E5.BIN --rom-odd $(IMAGES)/272E5.BIN --nvram $(BUILD)/ds200.nvram --network mop --load $(NAME).SYS $(SIMFLAGS)

clean:
	rm -rf $(BUILD) $(NAME).SYS

.PHONY: all run clean
