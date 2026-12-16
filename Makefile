CXX      ?= g++
CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++17 -Wall -Wextra -Wpedantic
PREFIX   ?= /usr/local

# forkpty() lives in libutil on Linux and in the system library on macOS.
ifneq ($(shell uname -s),Darwin)
LDLIBS += -lutil
endif

LIB  = build/line_tracker.o build/status.o build/session.o build/terminal.o

all: rollcall

rollcall: build/main.o $(LIB)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/unit: build/unit.o $(LIB)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/%.o: src/%.cpp $(wildcard src/*.hpp) | build
	$(CXX) $(CXXFLAGS) -c -o $@ $<

build/unit.o: tests/unit.cpp $(wildcard src/*.hpp) | build
	$(CXX) $(CXXFLAGS) -Isrc -c -o $@ $<

build:
	mkdir -p build

test: rollcall build/unit
	./build/unit
	python3 tests/integration.py

demo: rollcall
	./rollcall -f examples/demo.txt

install: rollcall
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 rollcall $(DESTDIR)$(PREFIX)/bin/rollcall

clean:
	rm -rf build rollcall

.PHONY: all test demo install clean
