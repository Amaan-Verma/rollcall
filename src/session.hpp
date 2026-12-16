// One command running in its own pseudo-terminal (PTY).
#pragma once
#include <chrono>
#include <string>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <termios.h>

#include "line_tracker.hpp"
#include "status.hpp"

using Clock = std::chrono::steady_clock;

class Session {
public:
    Session(std::string name, std::string command);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    bool start(const winsize& size);
    void resize(const winsize& size);
    void requestStop();                    // polite hang-up, then a hard kill
    void killNow();
    void tick();                           // collect exit code, enforce kill

    std::string readOutput(bool attached); // returns the new bytes
    void queueInput(const std::string& bytes);
    void flushInput();

    State state(double quietAfter) const;
    long secondsRunning() const;
    std::string lastLine() const { return tracker_.last(); }
    std::string replay() const;            // recent output, safe to print again

    const std::string& name() const { return name_; }
    int fd() const { return master_; }
    bool wantsWrite() const { return !input_.empty(); }
    bool finished() const { return finished_; }
    int exitCode() const { return exitCode_; }

private:
    void closeMaster();
    void signalGroups(int signal);

    std::string name_;
    std::string command_;
    int master_ = -1;
    pid_t pid_ = -1;
    LineTracker tracker_;
    std::string history_;
    std::string input_;
    bool finished_ = false;
    bool stopRequested_ = false;
    int exitCode_ = 0;
    Clock::time_point started_, ended_, lastOutput_, killAt_;
};

// Removes questions to the terminal from saved output. Printing them again
// would make the terminal "type" an answer into the program.
std::string withoutQueries(const std::string& output);
