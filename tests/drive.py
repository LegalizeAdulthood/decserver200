#!/usr/bin/env python3
#
#  drive.py - script a ds200sim console session through pipes
#
# Copyright (c) 2026 Large Scale Systems Museum
# By Dave McGuire <mcguire@lssmuseum.org>
#
# Usage: drive.py SCRIPT -- SIM ARGS...
# SCRIPT is a file of lines: "expect REGEX", "send TEXT" (\r, \n escapes),
# "sleep SECONDS", "timeout SECONDS".  All console output is copied to
# stdout; the simulator's stderr goes to stderr.  Exits 0 if every expect
# matched, 1 otherwise.  The simulator is always terminated at the end.
#

import os
import re
import select
import subprocess
import sys
import time


def main():
    sep = sys.argv.index("--")
    script = open(sys.argv[1]).read().splitlines()
    cmd = sys.argv[sep + 1:]
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    buf = b""
    pos = 0
    timeout = 60.0
    ok = True

    def pump(wait):
        nonlocal buf
        r, _, _ = select.select([p.stdout], [], [], wait)
        if r:
            data = os.read(p.stdout.fileno(), 65536)
            if not data:
                return False
            sys.stdout.write(data.decode("latin-1"))
            sys.stdout.flush()
            buf += data
        return True

    try:
        for line in script:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            op, _, arg = line.partition(" ")
            if op == "timeout":
                timeout = float(arg)
            elif op == "sleep":
                end = time.time() + float(arg)
                while time.time() < end:
                    pump(0.05)
            elif op == "send":
                text = arg.encode().decode("unicode_escape").encode("latin-1")
                p.stdin.write(text)
                p.stdin.flush()
            elif op == "expect":
                rx = re.compile(arg.encode())
                end = time.time() + timeout
                while True:
                    m = rx.search(buf, pos)
                    if m:
                        pos = m.end()
                        break
                    if time.time() > end or p.poll() is not None:
                        sys.stderr.write("\n*** drive.py: no match for %r\n" % arg)
                        ok = False
                        break
                    pump(0.05)
                if not ok:
                    break
        end = time.time() + 0.5
        while time.time() < end and pump(0.05):
            pass
    finally:
        if p.poll() is None:
            p.terminate()
            try:
                p.wait(5)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()
    sys.stderr.write("\n*** drive.py: simulator exit status %s\n" % p.returncode)
    sys.exit(0 if ok else 1)


main()
