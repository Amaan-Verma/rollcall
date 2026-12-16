#include "terminal.hpp"

#include <cerrno>
#include <poll.h>
#include <unistd.h>

Terminal::Terminal() {
    tcgetattr(STDIN_FILENO, &original_);
    termios raw = original_;
    cfmakeraw(&raw);
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    write("\x1b[?1049h\x1b[2J");
}

Terminal::~Terminal() {
    reset();
    write("\x1b[?7h\x1b[?25h\x1b[?1049l");
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &original_);
}

winsize Terminal::size() const {
    winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) < 0 || ws.ws_row == 0 || ws.ws_col == 0) {
        ws.ws_row = 24;
        ws.ws_col = 80;
    }
    return ws;
}

void Terminal::write(const std::string& bytes) {
    size_t done = 0;
    while (done < bytes.size()) {
        const ssize_t n = ::write(STDOUT_FILENO, bytes.data() + done, bytes.size() - done);
        if (n > 0) {
            done += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && errno == EAGAIN) {
            pollfd p{STDOUT_FILENO, POLLOUT, 0};
            poll(&p, 1, 100);
        } else {
            return;  // the terminal is gone
        }
    }
}

void Terminal::reset() {
    write("\x1b[?1000l\x1b[?1002l\x1b[?1003l\x1b[?1004l\x1b[?1006l"  // mouse, focus
          "\x1b[?2004l\x1b[?1l\x1b>"                                  // paste, keys
          "\x1b[<u\x1b[>4;0m"                                         // extended keys
          "\x1b[r\x1b[0m\x1b(B\x1b[?25h"                              // scrolling, colour
          "\x1b[?1049h\x1b[2J\x1b[H");
}
