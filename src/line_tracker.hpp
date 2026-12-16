// Turns raw terminal output into plain text lines, so we can tell what a
// program last said. This is a small approximation, not a full emulator.
#pragma once
#include <cstddef>
#include <deque>
#include <string>
#include <vector>

class LineTracker {
public:
    void feed(const char* data, size_t size);
    void clear();
    void setRows(int rows) { rows_ = rows; }

    // The last non-blank lines, oldest first.
    std::vector<std::string> recent(size_t count) const;
    std::string last() const;

    // True if the program rang the bell since the last call to clear().
    bool bell() const { return bell_; }

    // Answers to questions the program asked the terminal (for example
    // "where is the cursor?"). Needed while no real terminal is attached.
    std::string takeReplies();

private:
    enum class Mode { Text, Escape, EscapeSkip, Csi, String, StringEscape };

    void newline();
    void putByte(char c);
    void finishCsi(char command);

    Mode mode_ = Mode::Text;
    std::string params_;
    std::deque<std::string> lines_;
    std::string current_;
    std::string replies_;
    // Rough cursor position, only used to answer the program's questions.
    int rows_ = 24;
    int row_ = 1;
    int column_ = 1;
    bool carriageReturn_ = false;
    bool bell_ = false;
};
