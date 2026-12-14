#!/usr/bin/env python3
#
#  serialline.py - check the serial: line backend of ds200sim
#
# Copyright (c) 2026 Large Scale Systems Museum
# By Dave McGuire <mcguire@lssmuseum.org>
#
# Creates a pseudo-terminal pair and gives the simulator its slave side as
# the serial device of port 2, standing in for a host serial port; no real
# serial port is used or opened.  On the master side, as the terminal, it
# logs in and checks that the device follows the port's speed (SET PORT 2
# SPEED 2400), that the simulator reports the device's lack of modem
# control lines, and that output is held, not lost, while the terminal
# reads nothing: more is asked for than the pseudo-terminal can buffer,
# and every display must arrive whole.
#
# Usage: serialline.py SIM NVRAM
#

import os
import re
import select
import subprocess
import sys
import termios
import time
import tty


class Run:
    def __init__(self, sim, nvram, device):
        self.p = subprocess.Popen([sim, "--network", "mop", "--nvram", nvram,
                                   "--seconds", "900", "--console", "none",
                                   "--port", "2=serial:" + device],
                                  stdin=subprocess.DEVNULL,
                                  stdout=subprocess.DEVNULL,
                                  stderr=subprocess.PIPE)
        os.set_blocking(self.p.stderr.fileno(), False)
        self.err = b""

    def messages(self):
        try:
            data = os.read(self.p.stderr.fileno(), 65536)
            if data:
                self.err += data
        except BlockingIOError:
            pass
        return self.err.decode("latin-1")

    def stop(self):
        self.p.terminate()
        try:
            self.p.wait(10)
        except subprocess.TimeoutExpired:
            self.p.kill()
            self.p.wait()
        self.messages()


def read(run, fd, wait):
    run.messages()
    r, _, _ = select.select([fd], [], [], wait)
    if not r:
        return b""
    try:
        return os.read(fd, 65536)
    except BlockingIOError:
        return b""


def expect(run, fd, pattern, timeout, log=True):
    buf = b""
    end = time.time() + timeout
    while time.time() < end:
        data = read(run, fd, 0.1)
        if data:
            buf += data
            if log:
                sys.stdout.write(data.decode("latin-1").replace("\r", ""))
                sys.stdout.flush()
            if re.search(pattern, buf):
                return buf
    return None


def capacity():
    """How much a pseudo-terminal holds before its slave's writes block"""
    master, slave = os.openpty()
    tty.setraw(slave)
    os.set_blocking(slave, False)
    total = 0
    try:
        while True:
            total += os.write(slave, b"x" * 512)
    except BlockingIOError:
        pass
    os.close(slave)
    os.close(master)
    return total


def speeds(fd):
    attrs = termios.tcgetattr(fd)
    return attrs[4], attrs[5]


def main():
    sim, nvram = sys.argv[1], sys.argv[2]
    master, slave = os.openpty()
    device = os.ttyname(slave)
    run = Run(sim, nvram, device)
    ok = True

    def check(condition, what):
        nonlocal ok
        print("\n%s: %s" % ("ok" if condition else "FAILED", what))
        if not condition:
            ok = False

    try:
        end = time.time() + 10
        while time.time() < end and "serial device" not in run.messages():
            time.sleep(0.1)
        os.close(slave)
        check("no modem control lines" in run.messages(),
              "the pseudo-terminal's missing modem lines are reported")

        got = False
        for _ in range(30):
            os.write(master, b"\r")
            if expect(run, master, rb"Enter username>", 2):
                got = True
                break
        check(got, "username prompt on port 2")
        if not got:
            return 1
        os.write(master, b"tester\r")
        check(expect(run, master, rb"\nLocal> ", 10) is not None, "login")

        os.write(master, b"SET PRIVILEGED\r")
        expect(run, master, rb"Password>", 10)
        os.write(master, b"SYSTEM\r")
        expect(run, master, rb"\nLocal> ", 10)
        os.write(master, b"SET PORT 2 SPEED 2400\r")
        expect(run, master, rb"\nLocal> ", 10)
        time.sleep(1)
        check(speeds(master) == (termios.B2400, termios.B2400),
              "the device follows SET PORT 2 SPEED 2400")
        check(re.search(r"port 2: \S+ at 2400 8N1", run.messages())
              is not None, "the new speed is reported")

        count = 14
        for _ in range(count):
            os.write(master, b"SHOW PORT 1-8\r")
            time.sleep(1.5)
        held = b""
        quiet = time.time() + 5
        while time.time() < quiet:
            data = read(run, master, 0.2)
            if data:
                held += data
                quiet = time.time() + 5
        text = held.decode("latin-1").replace("\r", "")
        commands = text.count("SHOW PORT 1-8\n")
        whole = len(re.findall(r"\nPort 8: .*?Server:", text))
        print("\n%d bytes after the terminal resumed reading; %d commands "
              "echoed, %d complete displays" % (len(held), commands, whole))
        check(len(held) > capacity(),
              "more output than the pseudo-terminal holds")
        check(commands > 0 and whole == commands,
              "every display arrived whole")
        os.close(master)
    finally:
        run.stop()
        sys.stdout.write(run.err.decode("latin-1"))

    print("\n*** result: %s" % ("ok" if ok else "FAILED"))
    return 0 if ok else 1


sys.exit(main())
