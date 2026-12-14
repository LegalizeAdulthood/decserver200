# Musashi

This directory holds Musashi, Karl Stenerud's portable Motorola 680x0 emulator in C, used by
`ds200sim` as its 68000.  It is third-party code, vendored unmodified.

| Item       | Value                                                                    |
|------------|--------------------------------------------------------------------------|
| Origin     | https://github.com/kstenerud/Musashi, commit 313ebf1b                    |
| Version    | 4.60 (the version in `m68kcpu.c`; `readme.txt` still says 4.10)           |
| License    | MIT (see the notice at the top of each source file and `history.txt`)    |
| SoftFloat  | `softfloat/` is John R. Hauser's SoftFloat release 2b, as repackaged for MAME, under its own license (the notice at the top of `softfloat/softfloat.c`; see also `softfloat/README.txt`) |

The files kept are `m68k.h`, `m68kconf.h`, `m68kcpu.c`, `m68kcpu.h`, `m68kdasm.c`,
`m68kfpu.c`, `m68kmmu.h`, `m68kmake.c`, `m68k_in.c`, `softfloat/`, `readme.txt` and
`history.txt`.  Musashi's own Makefile, examples and tests are not included.

## How it is built and configured

No file here is changed.  The configuration is Musashi's documented mechanism: every file is
compiled with `-DMUSASHI_CNF='"musashi_conf.h"'`, so `m68k.h` includes our
`src/sim/musashi_conf.h` instead of `m68kconf.h`; that file sets the options the simulator needs
(68000 only, interrupt acknowledge callback, trace, address errors, separate instruction reads,
instruction hook) and then includes `m68kconf.h` for the defaults of everything else.

The top-level Makefile builds the generator `m68kmake` into `build/musashi/` and runs it on
`m68k_in.c` to produce `m68kops.c` and `m68kops.h` there.  The Musashi sources are compiled
without the project's warning options.

## Formatting

This directory is excluded from the house formatter (`FORMAT_FILES` in the Makefile filters out
`src/sim/musashi/`): the code keeps its author's layout, so that it can be compared with and
updated from upstream.
