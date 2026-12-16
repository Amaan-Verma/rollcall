#include "line_tracker.hpp"

#include <algorithm>
#include <cstdlib>

namespace {
constexpr size_t kMaxLines = 50;
constexpr size_t kMaxLineBytes = 2000;
constexpr size_t kMaxParams = 64;

bool isBlank(const std::string& s) {
    return s.find_first_not_of(" \t") == std::string::npos;
}

std::string trim(const std::string& s) {
    size_t first = s.find_first_not_of(" \t");
    if (first == std::string::npos) return "";
    return s.substr(first, s.find_last_not_of(" \t") - first + 1);
}
}  // namespace

void LineTracker::clear() {
    lines_.clear();
    current_.clear();
    carriageReturn_ = false;
    bell_ = false;
}

std::string LineTracker::takeReplies() {
    std::string out;
    out.swap(replies_);
    return out;
}

void LineTracker::newline() {
    lines_.push_back(current_);
    current_.clear();
    carriageReturn_ = false;
    if (lines_.size() > kMaxLines) lines_.pop_front();
}

void LineTracker::putByte(char c) {
    // A lone carriage return means "write over this line" (progress bars).
    if (carriageReturn_) {
        current_.clear();
        carriageReturn_ = false;
    }
    if (current_.size() < kMaxLineBytes) current_ += c;
}

void LineTracker::finishCsi(char command) {
    const int n = std::max(1, std::atoi(params_.c_str()));
    const size_t semicolon = params_.find(';');
    const int second = semicolon == std::string::npos
                           ? 1 : std::max(1, std::atoi(params_.c_str() + semicolon + 1));
    switch (command) {  // first, where the cursor goes
        case 'H': case 'f': row_ = n; column_ = second; break;
        case 'A': row_ -= n; break;
        case 'B': row_ += n; break;
        case 'C': column_ += n; break;
        case 'D': column_ -= n; break;
        case 'E': row_ += n; column_ = 1; break;
        case 'F': row_ -= n; column_ = 1; break;
        case 'G': column_ = n; break;
        case 'd': row_ = n; break;
        default: break;
    }
    row_ = std::min(std::max(row_, 1), rows_);
    column_ = std::max(column_, 1);

    switch (command) {  // then, what that does to the text
        case 'H': case 'f': case 'd': case 'B': case 'E':
            newline();  // moved to another row
            break;
        case 'A': case 'F':  // moved up: those rows are about to be redrawn
            for (int i = 0; i < n && !lines_.empty(); ++i) lines_.pop_back();
            current_.clear();
            break;
        case 'G':  // moved to a column; column 1 acts like a carriage return
            if (n == 1) carriageReturn_ = true;
            break;
        case 'C':  // moved right: some programs draw spaces this way
            putByte(' ');
            break;
        case 'J':
            if (params_ == "2" || params_ == "3") {
                lines_.clear();
                current_.clear();
            }
            break;
        case 'n':
            if (params_ == "6") 
                replies_ += "\x1b[" + std::to_string(row_) + ";" + std::to_string(column_) + "R";
            if (params_ == "5") replies_ += "\x1b[0n";
            break;
        case 'c':
            if (params_.empty() || params_ == "0") replies_ += "\x1b[?1;2c";
            break;
        default:
            break;  // colours and everything else do not change the text
    }
}

void LineTracker::feed(const char* data, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        const char c = data[i];
        const unsigned char u = static_cast<unsigned char>(c);
        switch (mode_) {
            case Mode::Text:
                if (c == '\x1b') mode_ = Mode::Escape;
                else if (c == '\n') { newline(); row_ = std::min(row_ + 1, rows_); }
                else if (c == '\r') { carriageReturn_ = true; column_ = 1; }
                else if (c == '\a') bell_ = true;
                else if (c == '\b') {
                    if (!current_.empty()) current_.pop_back();
                    column_ = std::max(column_ - 1, 1);
                }
                else if (c == '\t') putByte(' ');
                else if (u >= 0x20 && u != 0x7f) {
                    putByte(c);
                    if ((u & 0xc0) != 0x80) ++column_;  // count characters, not bytes
                }
                break;
            case Mode::Escape:
                if (c == '[') { mode_ = Mode::Csi; params_.clear(); }
                else if (c == ']' || c == 'P' || c == '_' || c == '^' || c == 'X')
                    mode_ = Mode::String;
                else if (u >= 0x20 && u <= 0x2f) mode_ = Mode::EscapeSkip;
                else mode_ = Mode::Text;
                break;
            case Mode::EscapeSkip:
                mode_ = Mode::Text;
                break;
            case Mode::Csi:
                if (u >= 0x40 && u <= 0x7e) {
                    mode_ = Mode::Text;
                    finishCsi(c);
                } else if (params_.size() < kMaxParams) {
                    params_ += c;
                }
                break;
            case Mode::String:  // titles, links: ends with BEL or ESC backslash
                if (c == '\a') mode_ = Mode::Text;
                else if (c == '\x1b') mode_ = Mode::StringEscape;
                break;
            case Mode::StringEscape:
                mode_ = c == '\\' ? Mode::Text : Mode::String;
                break;
        }
    }
}

std::vector<std::string> LineTracker::recent(size_t count) const {
    std::vector<std::string> out;
    if (count > 0 && !isBlank(current_)) out.push_back(trim(current_));
    for (auto it = lines_.rbegin(); it != lines_.rend() && out.size() < count; ++it)
        if (!isBlank(*it)) out.push_back(trim(*it));
    std::reverse(out.begin(), out.end());
    return out;
}

std::string LineTracker::last() const {
    auto lines = recent(1);
    return lines.empty() ? "" : lines.back();
}
