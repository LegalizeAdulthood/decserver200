#!/usr/bin/env python3
#
#  netlines.py - check the TCP and pseudo-terminal line backends of ds200sim
#
# Copyright (c) 2026 Large Scale Systems Museum
# By Dave McGuire <mcguire@lssmuseum.org>
#
# Starts the simulator with port 2 on a TCP listener and port 3 on a
# pseudo-terminal (one it creates; nothing else), logs in on both, and
# runs a command.
#
# Usage: netlines.py SIM NVRAM TCPPORT
#

import os
import re
import select
import socket
import subprocess
import sys
import time


def expect(read, pattern, timeout, log):
    buf = b""
    end = time.time() + timeout
    while time.time() < end:
        data = read(0.1)
        if data:
            buf += data
            log.write(data.decode("latin-1").replace("\r", ""))
            log.flush()
            if re.search(pattern, buf):
                return True
    return False


def main():
    sim, nvram, tcp_port = sys.argv[1], sys.argv[2], int(sys.argv[3])
    p = subprocess.Popen([sim, "--network", "mop", "--nvram", nvram,
                          "--seconds", "900", "--console", "none",
                          "--port", "2=tcp:%d" % tcp_port, "--port", "3=pty"],
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.PIPE)
    ok = True
    try:
        pty_name = None
        end = time.time() + 10
        err = b""
        while time.time() < end and pty_name is None:
            r, _, _ = select.select([p.stderr], [], [], 0.1)
            if r:
                err += os.read(p.stderr.fileno(), 4096)
                m = re.search(rb"pseudo-terminal (/dev/\S+)\r?\n", err)
                if m:
                    pty_name = m.group(1).decode()
        sys.stdout.write(err.decode())
        if pty_name is None:
            print("no pseudo-terminal reported")
            return 1
        time.sleep(3)
        s = socket.create_connection(("127.0.0.1", tcp_port))
        s.setblocking(False)
        fd = os.open(pty_name, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)

        def read_tcp(wait):
            r, _, _ = select.select([s], [], [], wait)
            return s.recv(4096) if r else b""

        def read_pty(wait):
            r, _, _ = select.select([fd], [], [], wait)
            try:
                return os.read(fd, 4096) if r else b""
            except BlockingIOError:
                return b""

        for name, read, write in (("TCP port 2", read_tcp, s.send),
                                  ("pty port 3", read_pty,
                                   lambda b: os.write(fd, b))):
            print("\n=== %s" % name)
            got = False
            for _ in range(10):
                write(b"\r")
                if expect(read, rb"Enter username>", 2, sys.stdout):
                    got = True
                    break
            if not got:
                print("\n*** no username prompt on %s" % name)
                ok = False
                continue
            write(b"user%s\r" % name[-1].encode())
            if not expect(read, rb"\nLocal> ", 10, sys.stdout):
                ok = False
                continue
            write(b"SHOW USERS\r")
            if not expect(read, rb"\nLocal> ", 10, sys.stdout):
                ok = False
        s.close()
        os.close(fd)
    finally:
        p.terminate()
        p.wait(5)
        sys.stdout.write(p.stderr.read().decode())
    print("\n*** result: %s" % ("ok" if ok else "FAILED"))
    return 0 if ok else 1


sys.exit(main())
