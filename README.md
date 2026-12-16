# Rollcall

Run several coding agents at once and see which one needs you.

![Rollcall showing four sessions, one waiting for an answer](docs/screenshot.svg)

When a few agents run in different terminals, one of them is often stuck on a
yes/no question while you look at another. Rollcall puts them in one list and
marks the one that is waiting. Press its number, answer, and go back.

It is written in C++17 with no dependencies. It works with any command, not
only agents.

## Try it

You need Linux (or WSL), `make` and a C++17 compiler. macOS support is written
but has not been tried on a real Mac yet.

```sh
make
make demo
```

The demo uses a fake agent, so it needs no account. When "fix login bug" turns
to `WAITING`, press `w`, type `y` and Enter, then press `Ctrl+]`.

## Use it

```sh
./rollcall 'fix login::claude' 'write tests::codex' 'make build'
./rollcall -f examples/demo.txt
```

Quote each command. `name::command` gives it a short name. Up to nine commands.

| Key | What it does |
|---|---|
| `1`-`9` | Open that session |
| Up, Down, Enter | Choose and open a session |
| `w` | Open the next session that is waiting |
| `Ctrl+]` | Leave the session and go back to the list |
| `x` | Stop the selected session |
| `r` | Restart the selected session once it has ended |
| `q` | Quit, and stop everything |

| Option | What it does |
|---|---|
| `-f <file>` | Read commands from a file, one per line |
| `-q <seconds>` | Silence before a session counts as quiet (default 3) |
| `--no-bell` | Do not ring when a session starts waiting |

## What the states mean

| State | Rule |
|---|---|
| `WORKING` | It printed something in the last 3 seconds |
| `WAITING` | It went silent after asking a question or ringing the bell |
| `QUIET` | It went silent, with no sign of a question |
| `DONE` | It ended with exit code 0 |
| `FAILED` | It ended with any other exit code |
| `STOPPED` | You stopped it |

## Where it gets things wrong

Rollcall only sees the text a program prints, so `WAITING` is a guess.

- An unusual question shows as `QUIET`, not `WAITING`.
- Text that looks like a question, followed by slow silent work, shows as
  `WAITING`.
- An agent that animates its screen while it waits shows as `WORKING`.
- Reopening a session prints its last 256 KB again and asks the program to
  redraw. Some full-screen programs may look wrong until their next redraw.
- Sessions end when Rollcall ends. There is no background service.

A hook inside each agent would be more reliable than reading its output, but it
would need separate work for every agent.

## How it works

See [docs/how-it-works.md](docs/how-it-works.md).

## Tests

```sh
make test
```

The unit tests cover text parsing and the state rules. The integration tests
(Python 3.9 or later) run the real program in a pseudo-terminal and press keys.

## How it was made

Written with Claude (Opus 5.5) as the coding agent.

## License

[MIT](LICENSE)
