#!/usr/bin/env python3
#
#  timelimit.py - run a command with a time limit
#
# Copyright (c) 2026 Large Scale Systems Museum
# By Dave McGuire <mcguire@lssmuseum.org>
#
# Runs COMMAND in a process group of its own and, if it has not finished
# after SECONDS, stops the whole group (SIGTERM, then SIGKILL five seconds
# later), so that a simulator started by a hung test script is stopped
# with it.  The exit status is the command's, or 124 if the time ran out,
# as with GNU timeout, which MacOS X does not have.
#
# Usage: timelimit.py SECONDS COMMAND [ARGUMENT...]
#

import os
import signal
import subprocess
import sys


def stop(proc):
    for sig in (signal.SIGTERM, signal.SIGKILL):
        try:
            os.killpg(proc.pid, sig)
        except ProcessLookupError:
            return
        try:
            proc.wait(timeout=5)
            return
        except subprocess.TimeoutExpired:
            pass


def main():
    if len(sys.argv) < 3:
        print("Usage: timelimit.py SECONDS COMMAND [ARGUMENT...]", file=sys.stderr)
        return 2
    limit = float(sys.argv[1])
    proc = subprocess.Popen(sys.argv[2:], start_new_session=True)
    try:
        status = proc.wait(timeout=limit)
    except subprocess.TimeoutExpired:
        stop(proc)
        print("timelimit.py: %s stopped after %g seconds" % (sys.argv[2], limit),
              file=sys.stderr)
        return 124
    except KeyboardInterrupt:
        stop(proc)
        return 130
    if status < 0:
        return 128 - status
    return status


if __name__ == "__main__":
    sys.exit(main())
