# How Rollcall works

```text
keyboard ──> main.cpp ──> session.cpp ──> PTY ──> agent
                                                    │
screen  <── main.cpp <── session.cpp <── PTY <──────┘
                              │
                              └─> line_tracker.cpp ─> status.cpp ─> WAITING
```

| File | Job |
|---|---|
| `main.cpp` | Options, the main loop, keys and the list |
| `session.cpp` | One command: start, read, write, stop |
| `line_tracker.cpp` | Turns terminal output into plain lines |
| `status.cpp` | Decides the state; no system calls |
| `terminal.cpp` | Your own terminal: raw mode, size, clean-up |

## Why a PTY and not a pipe

Programs check whether they are talking to a terminal. Through a pipe, many
turn off colour, hold back output or refuse to ask questions. `forkpty()` makes
a fake terminal. The child process gets one end and becomes the command;
Rollcall keeps the other end, called the master.

## One thread and one `poll()`

`poll()` sleeps until the keyboard or any session has data. It also wakes every
200 ms, because silence is not an event: something has to notice that three
seconds have passed.

Masters are non-blocking. If a program stops reading its input, the bytes wait
in a queue and `poll()` reports when there is room. Each session reads a limited
amount per turn, so a noisy one cannot freeze the rest.

## Raw mode

Normally the terminal acts on Ctrl+C itself. In raw mode the key arrives as
byte 3. Rollcall passes it to the open session, whose own PTY turns it into an
interrupt. Only that session is interrupted.

## Reading the last line

Output is text mixed with escape codes. `LineTracker` is a small state machine
that removes the codes but keeps their effect on lines. For example, a carriage
return starts the line again, as progress bars do. It remembers its place
between reads, because a code can be split across two of them.

## Answering for the terminal

Some programs ask the terminal where the cursor is and wait for the reply. A
session in the background has no real terminal, so Rollcall answers with an
approximate position. It first always answered "top-left", which made Vim beep,
and the beep made an idle Vim look like it was `WAITING`.

The same questions are removed when old output is printed again. Otherwise the
real terminal would answer them, and the answer would be typed into the program.

## Stopping

Stop sends `SIGHUP`, the signal a program gets when its terminal closes. If it
is still running after two seconds, it gets `SIGKILL`. Signals go to the whole
process group, so helpers started by the command stop too.
