// The user's own terminal: raw mode, size and drawing.
#pragma once
#include <string>
#include <sys/ioctl.h>
#include <termios.h>

class Terminal {
public:
    Terminal();   // enters raw mode and a separate screen
    ~Terminal();  // puts everything back
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;

    winsize size() const;
    void write(const std::string& bytes);
    void reset();  // undo modes that a session may have switched on

private:
    termios original_{};
};
