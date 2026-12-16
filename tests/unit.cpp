// Small unit tests with no framework.
#include <iostream>

#include "session.hpp"
#include "line_tracker.hpp"
#include "status.hpp"

static int failures = 0;
#define CHECK(condition)                                                   \
    do {                                                                   \
        if (!(condition)) {                                                \
            std::cerr << "FAILED line " << __LINE__ << ": " #condition "\n"; \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static LineTracker track(const std::string& s) {
    LineTracker t;
    t.feed(s.data(), s.size());
    return t;
}

int main() {
    // Plain text, colours, progress bars and titles.
    CHECK(track("one\r\ntwo\r\n").last() == "two");
    CHECK(track("\x1b[1;31mred\x1b[0m text").last() == "red text");
    CHECK(track("10%\r50%\r100%").last() == "100%");
    CHECK(track("\x1b]0;a title\ahello").last() == "hello");
    CHECK(!track("\x1b]0;a title\ahello").bell());
    CHECK(track("hello\a").bell());
    CHECK(track("a\x1b[1Cb").last() == "a b");
    CHECK(track("old\r\nspin 1\r\n\x1b[1Aspin 2").last() == "spin 2");
    CHECK(track("gone\x1b[2J").last().empty());
    CHECK(track("").last().empty());

    // An escape code split across two reads.
    LineTracker split;
    split.feed("\x1b[3", 3);
    split.feed("1mok", 4);
    CHECK(split.last() == "ok");

    // Programs may ask the terminal questions.
    LineTracker asks = track("\x1b[6n\x1b[c");
    CHECK(asks.takeReplies() == "\x1b[1;1R\x1b[?1;2c");
    CHECK(asks.takeReplies().empty());
    CHECK(track("\x1b[2;1H\xe2\x96\xbd\x1b[6n").takeReplies() == "\x1b[2;2R");
    CHECK(track("a\r\nbc\x1b[6n").takeReplies() == "\x1b[2;3R");
    CHECK(withoutQueries("a\x1b[6nb\x1b[cc\x1b[1md\a") == "abc\x1b[1md");
    CHECK(withoutQueries("x\x1b]11;?\x1b\\y") == "xy");

    // Questions.
    CHECK(looksLikeQuestion({"Apply edit? (y/n)"}));
    CHECK(looksLikeQuestion({"Overwrite file? [Y/n] "}));
    CHECK(looksLikeQuestion({"Do you want to proceed?", "1. Yes", "2. No"}));
    CHECK(looksLikeQuestion({"Which branch?"}));
    CHECK(looksLikeQuestion({"Password:"}));
    CHECK(!looksLikeQuestion({"Which branch?", "main", "Compiling..."}));
    CHECK(!looksLikeQuestion({"Errors:"}));
    CHECK(!looksLikeQuestion({}));

    // States.
    Facts f;
    f.askedSomething = true;
    f.idleSeconds = 1;
    CHECK(classify(f, 3) == State::Working);
    f.idleSeconds = 3;
    CHECK(classify(f, 3) == State::Waiting);
    f.askedSomething = false;
    CHECK(classify(f, 3) == State::Quiet);
    f.finished = true;
    CHECK(classify(f, 3) == State::Done);
    f.exitCode = 2;
    CHECK(classify(f, 3) == State::Failed);
    f.stoppedByUser = true;
    CHECK(classify(f, 3) == State::Stopped);

    // Formatting.
    CHECK(formatDuration(5) == "5s");
    CHECK(formatDuration(134) == "2m 14s");
    CHECK(formatDuration(3720) == "1h 2m");
    CHECK(fitText("hello", 3) == "hel");
    CHECK(fitText("h\xc3\xa9llo", 2) == "h\xc3\xa9");
    CHECK(fitText("a\xc2\x9b" "b", 5) == "ab");

    if (failures == 0) std::cout << "unit tests passed\n";
    return failures == 0 ? 0 : 1;
}
