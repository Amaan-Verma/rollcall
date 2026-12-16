// Decides what a session is doing. Pure functions, so they are easy to test.
#pragma once
#include <string>
#include <vector>

enum class State { Working, Waiting, Quiet, Done, Failed, Stopped };

struct Facts {
    bool finished = false;
    bool stoppedByUser = false;
    int exitCode = 0;
    double idleSeconds = 0;
    bool askedSomething = false;
};

State classify(const Facts& facts, double quietAfter);
bool looksLikeQuestion(const std::vector<std::string>& recentLines);

const char* stateName(State state);
std::string formatDuration(long seconds);

// Cuts text to a number of characters without splitting a UTF-8 character.
std::string fitText(const std::string& text, size_t width);
