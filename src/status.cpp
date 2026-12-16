#include "status.hpp"

#include <algorithm>
#include <cctype>

namespace {
std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}
}  // namespace

State classify(const Facts& f, double quietAfter) {
    if (f.finished) {
        if (f.stoppedByUser) return State::Stopped;
        return f.exitCode == 0 ? State::Done : State::Failed;
    }
    if (f.idleSeconds < quietAfter) return State::Working;
    return f.askedSomething ? State::Waiting : State::Quiet;
}

bool looksLikeQuestion(const std::vector<std::string>& lines) {
    if (lines.empty()) return false;

    // Menus put the question a few lines above the cursor, so clear phrases
    // count anywhere in the recent lines.
    static const char* const phrases[] = {
        "(y/n", "[y/n", "(yes/no", "[yes/no", "do you want to",
        "would you like to", "press enter to", "press any key",
    };
    for (const auto& line : lines) {
        const std::string text = lower(line);
        for (const char* phrase : phrases)
            if (contains(text, phrase)) return true;
    }

    // Weaker hints only count on the very last line.
    const std::string last = lower(lines.back());
    if (last.empty()) return false;
    if (last.back() == '?') return true;
    return last.back() == ':' &&
           (contains(last, "password") || contains(last, "passphrase"));
}

const char* stateName(State state) {
    switch (state) {
        case State::Working: return "WORKING";
        case State::Waiting: return "WAITING";
        case State::Quiet:   return "QUIET";
        case State::Done:    return "DONE";
        case State::Failed:  return "FAILED";
        case State::Stopped: return "STOPPED";
    }
    return "?";
}

std::string formatDuration(long s) {
    if (s < 60) return std::to_string(s) + "s";
    if (s < 3600) return std::to_string(s / 60) + "m " + std::to_string(s % 60) + "s";
    return std::to_string(s / 3600) + "h " + std::to_string(s % 3600 / 60) + "m";
}

std::string fitText(const std::string& text, size_t width) {
    std::string out;
    size_t used = 0;
    for (size_t i = 0; i < text.size();) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        size_t length = c < 0x80 ? 1 : c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
        length = std::min(length, text.size() - i);
        if (used == width) break;
        // Skip stray bytes and C1 control characters.
        const bool stray = c >= 0x80 && c < 0xc0;
        const bool control = c == 0xc2 && length == 2 &&
                             static_cast<unsigned char>(text[i + 1]) < 0xa0;
        if (!stray && !control) {
            out += text.substr(i, length);
            ++used;
        }
        i += length;
    }
    return out;
}
