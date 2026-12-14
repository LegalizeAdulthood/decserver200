#!/bin/sh
#
#  regress.sh - run the ds200sim validation steps
#
# Copyright (c) 2026 Large Scale Systems Museum
# By Dave McGuire <mcguire@lssmuseum.org>
#
# Runs the boot ROM's self tests, the MOP load of PR0801ENG.SYS to the
# Local> prompt, manufacturing mode, fault injection, HELLO.SYS, the TCP
# and pty line backends, NETMON.SYS (the SDK's Ethernet library) and the
# serial: backend, and prints a summary.  Uses only pipes, a TCP port on
# 127.0.0.1, pseudo-terminals the simulator creates, and a pseudo-terminal
# pair serialline.py creates; never a real serial port.  Work files go to
# a temporary directory, which is removed at the end.
#
# Usage: tests/regress.sh   (from the project directory, after make)
#

T=tests
SIM=./build/ds200sim
R=$(mktemp -d)
trap 'rm -rf "$R"' EXIT

echo "== 1a. fresh NVRAM: self tests, factory defaults, 901 banner, MOP load"
$SIM -v --network mop --nvram $R/nv.bin --seconds 70 </dev/null >$R/1a.out 2>$R/1a.err
echo "exit $?"
tr -d '\r' <$R/1a.out | grep -aE "^Local"
grep -E "halted|error log|self-test status|undecoded|spurious|MOP: load complete" $R/1a.err | sort -u

echo "== 1b. login, Local>, SHOW SERVER, SHOW PORT, HELP"
cat >$R/1b.txt <<'EOF'
timeout 60
expect 904- Image load complete
sleep 1
send \r
sleep 1
send \r
expect Enter username>
send tester\r
expect \nLocal>
send SHOW SERVER\r
expect \nLocal>
send SHOW PORT\r
expect \nLocal>
send HELP\r
expect Topic\?
send \r
expect \nLocal>
send LOGOUT\r
expect Logged out
EOF
python3 -I $T/drive.py $R/1b.txt -- $SIM --network mop --nvram $R/nv.bin --seconds 900 >$R/1b.out 2>&1
echo "drive exit $?"
tr -d '\r' <$R/1b.out | grep -aE "Enter username|^Local>|Uptime|Character Size|Topic|Logged out"

echo "== 1c. self tests and MOP load with other stations' traffic on the LAN"
$SIM -v --network mop --network-noise 300 --nvram $R/nv.bin --seconds 70 </dev/null >$R/1c.out 2>$R/1c.err
echo "exit $?"
tr -d '\r' <$R/1c.out | grep -aE "^Local"
grep -E "halted|error log" $R/1c.err | sort -u

echo "== 2. manufacturing mode, 400 simulated seconds"
cp $R/nv.bin $R/nvmfg.bin
$SIM -v --mfg-mode --nvram $R/nvmfg.bin --seconds 400 </dev/null >/dev/null 2>$R/2.err
echo "exit $?"
echo "passes (test 13 parity runs once a pass): $(grep -c 'RAM parity error at PC 181384' $R/2.err)"
grep -E "halted|error log|undecoded|spurious" $R/2.err | sort -u

echo "== 3. faults"
for f in prom-checksum rom-crc tick-timer nvram-checksum no-transceiver no-heartbeat; do
	cp $R/nv.bin $R/nvf.bin
	$SIM -v --fault $f --nvram $R/nvf.bin --seconds 25 </dev/null >$R/3.out 2>$R/3.err
	st=$?
	echo "-- $f: exit $st"
	tr -d '\r' <$R/3.out | grep -aE "^Local -9[2-5]"
	grep -E "error log: self test|self-test status" $R/3.err | sort -u
done

echo "== 4. HELLO.SYS"
cat >$R/4.txt <<'EOF'
timeout 60
expect restart\.
send abc
expect abc
send \x14
expect s\]
EOF
python3 -I $T/drive.py $R/4.txt -- $SIM --network mop --load build/HELLO.SYS --nvram $R/nv.bin --seconds 300 >$R/4.out 2>&1
echo "drive exit $?"
tr -d '\r' <$R/4.out | grep -aE "Hello|Load host|abc|s\]"

echo "== 5. TCP and pty ports"
python3 -I $T/timelimit.py 120 python3 -I $T/netlines.py $SIM $R/nv.bin 23452 >$R/5.out 2>&1
tail -1 $R/5.out

echo "== 6. NETMON.SYS: the SDK's Ethernet library, with other stations' traffic"
{
    echo "timeout 120"
    echo "expect restart the unit"
    echo "send v"
    echo "expect code 3"
    echo "send d"
    echo "expect Display off"
    for i in 1 2 3 4 5 6 7 8 9 10; do
	echo "send v"
	echo "expect PROGRAM sent"
    done
    echo "sleep 1"
    echo "send d"
    echo "expect Display on"
    echo "send p"
    echo "expect Promiscuous mode on"
    echo "expect > 08-00-2b-77"
    echo "send p"
    echo "expect Promiscuous mode off"
    echo "send l"
    echo "expect LAT multicast off"
    echo "sleep 3"
    echo "send s"
    echo "expect restarts"
} >$R/6.txt
python3 -I $T/drive.py $R/6.txt -- $SIM --network mop --network-noise 30 --load build/NETMON.SYS --nvram $R/nv.bin --seconds 600 >$R/6.out 2>&1
echo "drive exit $?"
tr -d '\r' <$R/6.out >$R/6.log
echo "VOLUNTEER shown: $(grep -ac 'MOP load .* code 3' $R/6.log)"
echo "promiscuous: $(grep -ac '> 08-00-2b-77' $R/6.log) frames to other stations"
echo "LAT frames after LAT multicast off: $(sed -n '/LAT multicast off/,$p' $R/6.log | grep -ac ' 6004 LAT ')"
grep -aE "^(Sent|LANCE) " $R/6.log | tail -2

echo "== 7. serial: line backend, on a pseudo-terminal this test creates"
python3 -I $T/timelimit.py 200 python3 -I $T/serialline.py $SIM $R/nv.bin >$R/7.out 2>&1
grep -aE "^(ok|FAILED):" $R/7.out
tail -1 $R/7.out
