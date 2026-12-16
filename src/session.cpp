#include "session.hpp"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

namespace {
constexpr size_t kMaxHistory = 256 * 1024;
constexpr size_t kMaxInput = 1024 * 1024;
constexpr auto kKillDelay = std::chrono::seconds(2);
}  // namespace

Session::Session(std::string name, std::string command)
    : name_(std::move(name)), command_(std::move(command)) {}

Session::~Session() {
    if (pid_ > 0 && !finished_) {
        signalGroups(SIGKILL);
        while (waitpid(pid_, nullptr, 0) < 0 && errno == EINTR) {}
    }
    closeMaster();
}

bool Session::start(const winsize& size) {
    closeMaster();
    tracker_ = LineTracker();
    tracker_.setRows(size.ws_row);
    history_.clear();
    input_.clear();
    finished_ = stopRequested_ = false;
    exitCode_ = 0;
    started_ = lastOutput_ = Clock::now();

    winsize ws = size;
    pid_ = forkpty(&master_, nullptr, nullptr, &ws);
    if (pid_ < 0) {
        master_ = -1;
        finished_ = true;
        exitCode_ = 127;
        ended_ = started_;
        return false;
    }
    if (pid_ == 0) {
        // Child. An ignored signal stays ignored after exec, so reset it.
        signal(SIGPIPE, SIG_DFL);
        execl("/bin/sh", "sh", "-c", command_.c_str(), static_cast<char*>(nullptr));
        perror("rollcall: /bin/sh");
        _exit(127);  // only reached if exec failed
    }
    // Other sessions must not inherit this descriptor, or this terminal would
    // stay open after we close it.
    fcntl(master_, F_SETFD, FD_CLOEXEC);
    fcntl(master_, F_SETFL, fcntl(master_, F_GETFL) | O_NONBLOCK);
    return true;
}

void Session::closeMaster() {
    if (master_ >= 0) close(master_);
    master_ = -1;
}

void Session::resize(const winsize& size) {
    tracker_.setRows(size.ws_row);
    if (master_ >= 0) ioctl(master_, TIOCSWINSZ, &size);
}

void Session::signalGroups(int signal) {
    if (pid_ <= 0 || finished_) return;
    // An interactive shell runs each job in its own group, so signal both the
    // shell's group and whichever group is in the foreground.
    const pid_t foreground = master_ >= 0 ? tcgetpgrp(master_) : -1;
    if (foreground > 1 && foreground != pid_) kill(-foreground, signal);
    kill(-pid_, signal);
}

void Session::requestStop() {
    if (finished_ || stopRequested_) return;
    stopRequested_ = true;
    killAt_ = Clock::now() + kKillDelay;
    signalGroups(SIGHUP);
    signalGroups(SIGCONT);  // a paused program cannot react to SIGHUP
}

void Session::killNow() { signalGroups(SIGKILL); }

void Session::tick() {
    if (finished_ || pid_ <= 0) return;
    if (stopRequested_ && Clock::now() >= killAt_) killNow();

    int status = 0;
    if (waitpid(pid_, &status, WNOHANG) != pid_) return;
    finished_ = true;
    ended_ = Clock::now();
    input_.clear();
    exitCode_ = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

std::string Session::readOutput(bool attached) {
    std::string fresh;
    char buffer[16384];
    // Limited rounds, so one noisy session cannot freeze the others.
    for (int round = 0; round < 8 && master_ >= 0; ++round) {
        const ssize_t n = read(master_, buffer, sizeof buffer);
        if (n > 0) {
            fresh.append(buffer, static_cast<size_t>(n));
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        } else {
            closeMaster();  // Linux reports EIO, macOS reports end of file
        }
    }
    if (fresh.empty()) return fresh;

    lastOutput_ = Clock::now();
    tracker_.feed(fresh.data(), fresh.size());
    const std::string replies = tracker_.takeReplies();
    if (!attached) queueInput(replies);  // otherwise the real terminal answers

    history_ += fresh;
    if (history_.size() > kMaxHistory) {
        // Cut at a line start, so we do not begin inside an escape code.
        size_t cut = history_.find('\n', history_.size() - kMaxHistory);
        history_.erase(0, cut == std::string::npos ? history_.size() - kMaxHistory : cut + 1);
    }
    return fresh;
}

void Session::queueInput(const std::string& bytes) {
    if (finished_ || master_ < 0 || bytes.empty()) return;
    if (input_.size() + bytes.size() > kMaxInput) return;
    input_ += bytes;
    // Enter answers the question, so forget it.
    if (bytes.find('\r') != std::string::npos) tracker_.clear();
    flushInput();
}

void Session::flushInput() {
    while (master_ >= 0 && !input_.empty()) {
        const ssize_t n = write(master_, input_.data(), input_.size());
        if (n > 0) input_.erase(0, static_cast<size_t>(n));
        else if (n < 0 && errno == EINTR) continue;
        else break;  // full: poll() tells us when to try again
    }
}

State Session::state(double quietAfter) const {
    Facts facts;
    facts.finished = finished_;
    facts.stoppedByUser = stopRequested_;
    facts.exitCode = exitCode_;
    facts.idleSeconds = std::chrono::duration<double>(Clock::now() - lastOutput_).count();
    facts.askedSomething = tracker_.bell() || looksLikeQuestion(tracker_.recent(6));
    return classify(facts, quietAfter);
}

long Session::secondsRunning() const {
    const auto end = finished_ ? ended_ : Clock::now();
    return static_cast<long>(std::chrono::duration_cast<std::chrono::seconds>(end - started_).count());
}

std::string Session::replay() const { return withoutQueries(history_); }

std::string withoutQueries(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size();) {
        if (in[i] != '\x1b' || i + 1 >= in.size()) {
            if (in[i] != '\a') out += in[i];  // do not ring old bells again
            ++i;
            continue;
        }
        size_t end = i + 2;
        bool drop = false;
        if (in[i + 1] == '[') {
            while (end < in.size() && !(in[end] >= 0x40 && in[end] <= 0x7e)) ++end;
            if (end < in.size()) {
                const char command = in[end++];
                const std::string body = in.substr(i + 2, end - i - 3);
                drop = command == 'c' || command == 'n' ||
                       (command == 'p' && body.find('$') != std::string::npos) ||
                       (command == 'q' && !body.empty() && body[0] == '>') ||
                       (command == 'u' && body == "?");
            }
        } else if (in[i + 1] == ']' || in[i + 1] == 'P') {
            while (end < in.size() && in[end] != '\a' &&
                   !(in[end] == '\x1b' && end + 1 < in.size() && in[end + 1] == '\\'))
                ++end;
            if (end < in.size()) end += in[end] == '\a' ? 1 : 2;
            drop = in[i + 1] == 'P' || in.substr(i, end - i).find(";?") != std::string::npos;
        }
        if (!drop) out.append(in, i, end - i);
        i = end;
    }
    return out;
}
