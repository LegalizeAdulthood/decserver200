# Tests

| File           | Purpose                                                                  |
|----------------|--------------------------------------------------------------------------|
| `regress.sh`   | the simulator's validation run: self tests, MOP load to `Local>`, manufacturing mode, fault injection, `HELLO.SYS`, TCP and pty lines, `NETMON.SYS` (the SDK's Ethernet library), the `serial:` backend |
| `drive.py`     | runs `ds200sim` with its console on pipes and follows a script of `expect`, `send`, `sleep` and `timeout` lines |
| `netlines.py`  | logs in through a TCP line and a pseudo-terminal the simulator creates   |
| `timelimit.py` | runs a command with a time limit, stopping it and the processes it started (GNU `timeout` is not on MacOS X) |
| `serialline.py`| gives the `serial:` backend the slave side of a pseudo-terminal pair it creates, as the terminal: logs in, checks that the device follows `SET PORT 2 SPEED 2400`, and that output is held, not lost, while the terminal does not read |

`make test` runs `make check` (the firmware sources reproduce the original images) and then
`tests/regress.sh`.  Nothing here opens a real serial port: the simulator's lines are pipes, TCP
sockets on 127.0.0.1, pseudo-terminals it creates itself, and, for the `serial:` backend, the
slave side of a pseudo-terminal pair that `serialline.py` creates and names to it.
