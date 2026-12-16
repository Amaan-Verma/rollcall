// Rollcall: run several coding agents and see which one needs you.
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <poll.h>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

#include "session.hpp"
#include "status.hpp"
#include "terminal.hpp"

namespace {
constexpr size_t kMaxSessions = 9;  // one number key each
constexpr char kBackKey = 0x1d;     // Ctrl+]
const std::string kBackKeyExtended = "\x1b[93;5u";  // same key, newer encoding

volatile sig_atomic_t gResized = 0;
volatile sig_atomic_t gQuit = 0;
void onResize(int) { gResized = 1; }
void onQuit(int) { gQuit = 1; }

struct Options {
    double quietAfter = 3;
    bool bell = true;
    std::vector<std::pair<std::string, std::string>> commands;  // name, command
};

const char kUsage[] =
    "Rollcall: run several coding agents and see which one needs you.\n\n"
    "usage: rollcall [options] <command>...\n\n"
    "  Quote each command. Name it with 'name::command'.\n"
    "  rollcall 'fix::claude' 'tests::codex' 'make build'\n\n"
    "options:\n"
    "  -f <file>      read commands from a file, one per line (# for comments)\n"
    "  -q <seconds>   silence before a session counts as quiet (default 3)\n"
    "  --no-bell      do not ring when a session starts waiting\n"
    "  -h, --help     show this help\n"
    "  --version      show the version\n";

std::string trim(const std::string& s) {
    const size_t first = s.find_first_not_of(" \t\r");
    if (first == std::string::npos) return "";
    return s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

void addCommand(Options& options, const std::string& text) {
    const size_t split = text.find("::");
    std::string name = split == std::string::npos ? "" : trim(text.substr(0, split));
    std::string command = trim(split == std::string::npos ? text : text.substr(split + 2));
    if (command.empty()) return;
    if (name.empty()) name = command;
    options.commands.emplace_back(name, command);
}

// Returns -1 to carry on, or an exit code.
int parseArguments(int argc, char** argv, Options& options) {
    bool onlyCommands = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (onlyCommands || arg.empty() || arg[0] != '-') {
            addCommand(options, arg);
        } else if (arg == "--") {
            onlyCommands = true;
        } else if (arg == "-h" || arg == "--help") {
            std::cout << kUsage;
            return 0;
        } else if (arg == "--version") {
            std::cout << "rollcall 0.1.0\n";
            return 0;
        } else if (arg == "--no-bell") {
            options.bell = false;
        } else if (arg == "-q" && i + 1 < argc) {
            char* end = nullptr;
            options.quietAfter = std::strtod(argv[++i], &end);
            if (end == argv[i] || *end != '\0' || !(options.quietAfter > 0)) {
                std::cerr << "rollcall: -q needs a number above 0\n";
                return 2;
            }
        } else if (arg == "-f" && i + 1 < argc) {
            std::ifstream file(argv[++i]);
            if (!file) {
                std::cerr << "rollcall: cannot read " << argv[i] << "\n";
                return 2;
            }
            for (std::string line; std::getline(file, line);)
                if (!trim(line).empty() && trim(line)[0] != '#') addCommand(options, line);
        } else {
            std::cerr << "rollcall: unknown or incomplete option " << arg << "\n";
            return 2;
        }
    }
    if (options.commands.empty()) {
        std::cerr << kUsage;
        return 2;
    }
    if (options.commands.size() > kMaxSessions) {
        std::cerr << "rollcall: at most " << kMaxSessions << " commands\n";
        return 2;
    }
    return -1;
}

const char* colour(State state) {
    switch (state) {
        case State::Working: return "\x1b[36m";
        case State::Waiting: return "\x1b[1;30;43m";
        case State::Done:    return "\x1b[32m";
        case State::Failed:  return "\x1b[1;31m";
        default:             return "\x1b[2m";
    }
}

class App {
public:
    App(const Options& options, Terminal& terminal)
        : options_(options), terminal_(terminal) {
        for (const auto& [name, command] : options.commands) {
            sessions_.push_back(std::make_unique<Session>(name, command));
            sessions_.back()->start(terminal_.size());
            previous_.push_back(State::Working);
        }
    }

    void run() {
        while (!quit_ && !gQuit) {
            if (gResized) {
                gResized = 0;
                for (auto& s : sessions_) s->resize(terminal_.size());
                if (attached_ < 0) terminal_.write("\x1b[2J");
            }
            updateStates();
            if (attached_ < 0) draw();
            waitForActivity();
        }
        stopAll();
    }

private:
    void waitForActivity() {
        std::vector<pollfd> fds{{STDIN_FILENO, POLLIN, 0}};
        for (auto& s : sessions_) {
            // poll() skips entries with a negative descriptor.
            const short events = static_cast<short>(POLLIN | (s->wantsWrite() ? POLLOUT : 0));
            fds.push_back({s->fd(), events, 0});
        }
        // Wake up regularly so timers move and silence is noticed.
        if (poll(fds.data(), fds.size(), 200) < 0) return;

        for (size_t i = 0; i < sessions_.size(); ++i) {
            const short got = fds[i + 1].revents;
            if (got & POLLOUT) sessions_[i]->flushInput();
            if (got & (POLLIN | POLLHUP | POLLERR)) {
                const bool attached = static_cast<int>(i) == attached_;
                const std::string fresh = sessions_[i]->readOutput(attached);
                if (attached) terminal_.write(fresh);
            }
        }
        if (fds[0].revents) readKeyboard();
    }

    void updateStates() {
        for (size_t i = 0; i < sessions_.size(); ++i) {
            const bool wasFinished = sessions_[i]->finished();
            sessions_[i]->tick();
            const State now = sessions_[i]->state(options_.quietAfter);
            if (now == State::Waiting && previous_[i] != State::Waiting && options_.bell)
                terminal_.write("\a");
            previous_[i] = now;
            if (!wasFinished && sessions_[i]->finished() && static_cast<int>(i) == attached_) {
                terminal_.write(sessions_[i]->readOutput(true));
                announceEnd(*sessions_[i]);
            }
        }
    }

    void announceEnd(const Session& s) {
        terminal_.write("\r\n\x1b[0;7m " + std::string(stateName(s.state(options_.quietAfter))) +
                        " (exit " + std::to_string(s.exitCode()) +
                        "). Ctrl+] goes back to the list. \x1b[0m\r\n");
    }

    void readKeyboard() {
        char buffer[4096];
        const ssize_t n = read(STDIN_FILENO, buffer, sizeof buffer);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
        if (n <= 0) {
            quit_ = true;  // our terminal was closed
            return;
        }
        const std::string keys(buffer, static_cast<size_t>(n));
        if (attached_ < 0) {
            handleListKeys(keys);
            return;
        }
        const size_t back = std::min(keys.find(kBackKey), keys.find(kBackKeyExtended));
        sessions_[attached_]->queueInput(keys.substr(0, back));
        if (back != std::string::npos) detach();
    }

    void handleListKeys(const std::string& keys) {
        const int count = static_cast<int>(sessions_.size());
        if (confirmQuit_) {
            confirmQuit_ = false;
            if (keys[0] == 'y' || keys[0] == 'Y') quit_ = true;
            return;
        }
        if (keys == "\x1b[A" || keys == "\x1bOA" || keys == "k") {
            selected_ = (selected_ + count - 1) % count;
        } else if (keys == "\x1b[B" || keys == "\x1bOB" || keys == "j") {
            selected_ = (selected_ + 1) % count;
        } else if (keys[0] >= '1' && keys[0] < '1' + count) {
            attach(keys[0] - '1');
        } else if (keys == "\r") {
            attach(selected_);
        } else if (keys == "w") {
            attachNextWaiting();
        } else if (keys == "x") {
            sessions_[selected_]->requestStop();
        } else if (keys == "r") {
            if (sessions_[selected_]->finished()) sessions_[selected_]->start(terminal_.size());
        } else if (keys == "q" || keys == "\x03") {
            if (running() == 0) quit_ = true;
            else confirmQuit_ = true;
        }
    }

    void attachNextWaiting() {
        const int count = static_cast<int>(sessions_.size());
        for (int step = 1; step <= count; ++step) {
            const int i = (selected_ + step) % count;
            if (sessions_[i]->state(options_.quietAfter) == State::Waiting) {
                attach(i);
                return;
            }
        }
    }

    void attach(int index) {
        attached_ = selected_ = index;
        Session& s = *sessions_[index];
        terminal_.reset();
        terminal_.write("\x1b[?7h" + s.replay());
        if (s.finished()) {
            announceEnd(s);
            return;
        }
        // Changing the size and back asks full-screen programs to redraw.
        winsize size = terminal_.size();
        winsize nudge = size;
        if (nudge.ws_row > 1) --nudge.ws_row;
        s.resize(nudge);
        s.resize(size);
    }

    void detach() {
        attached_ = -1;
        terminal_.reset();
    }

    int running() const {
        int n = 0;
        for (const auto& s : sessions_) n += !s->finished();
        return n;
    }

    void draw() {
        const size_t width = terminal_.size().ws_col;
        int waiting = 0;
        for (State s : previous_) waiting += s == State::Waiting;

        // Automatic wrapping is off, so a long line can never break the layout.
        std::string out = "\x1b[?25l\x1b[?7l\x1b[H";
        auto line = [&](const std::string& text) { out += text + "\x1b[0m\x1b[K\r\n"; };

        line("\x1b[1m Rollcall\x1b[0m  " +
             (waiting ? "\x1b[1;33m" + std::to_string(waiting) + " waiting for you"
                      : std::string("\x1b[2mnobody needs you")));
        line("");
        for (size_t i = 0; i < sessions_.size(); ++i) {
            const Session& s = *sessions_[i];
            const State state = previous_[i];
            auto pad = [](std::string text, size_t size) {
                size_t shown = 0;
                for (unsigned char c : text) shown += (c & 0xc0) != 0x80;
                if (shown < size) text.append(size - shown, ' ');
                return text;
            };
            std::string detail = s.lastLine();
            if (state == State::Failed) detail = "exit " + std::to_string(s.exitCode()) + "  " + detail;
            const size_t used = 4 + 18 + 1 + 9 + 1 + 9;
            line(std::string(static_cast<int>(i) == selected_ ? "\x1b[1m>" : " ") +
                 std::to_string(i + 1) + "  " + pad(fitText(s.name(), 17), 18) + "\x1b[0m " +
                 colour(state) + " " + pad(stateName(state), 8) + "\x1b[0m " +
                 pad(formatDuration(s.secondsRunning()), 9) + "\x1b[2m" +
                 fitText(detail, width > used ? width - used : 0));
        }
        line("");
        line(confirmQuit_
                 ? "\x1b[1;33m " + std::to_string(running()) + " still running. Stop them and quit? (y/n)"
                 : std::string("\x1b[2m 1-9 open   w next waiting   x stop   r restart   q quit"));
        line("\x1b[2m Inside a session, Ctrl+] comes back here.");
        terminal_.write(out + "\x1b[J");
    }

    void stopAll() {
        for (auto& s : sessions_) s->requestStop();
        const auto deadline = Clock::now() + std::chrono::milliseconds(2500);
        while (running() > 0 && Clock::now() < deadline) {
            for (auto& s : sessions_) {
                s->readOutput(false);  // keep reading, or a full terminal blocks exit
                s->tick();
            }
            usleep(20000);
        }
        // Anything left is killed by the Session destructor.
    }

    const Options& options_;
    Terminal& terminal_;
    std::vector<std::unique_ptr<Session>> sessions_;
    std::vector<State> previous_;
    int attached_ = -1;
    int selected_ = 0;
    bool confirmQuit_ = false;
    bool quit_ = false;
};

void handle(int signal, void (*handler)(int)) {
    struct sigaction action {};
    action.sa_handler = handler;
    sigemptyset(&action.sa_mask);
    sigaction(signal, &action, nullptr);
}
}  // namespace

int main(int argc, char** argv) {
    Options options;
    const int result = parseArguments(argc, argv, options);
    if (result >= 0) return result;

    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        std::cerr << "rollcall: needs to run in a terminal\n";
        return 2;
    }
    handle(SIGWINCH, onResize);
    handle(SIGTERM, onQuit);
    handle(SIGHUP, onQuit);
    handle(SIGPIPE, SIG_IGN);

    Terminal terminal;
    App(options, terminal).run();
    return 0;
}
