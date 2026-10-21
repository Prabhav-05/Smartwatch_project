# Host unit tests for the pure firmware logic (no Arduino toolchain needed).
# Usage: make test

CXX      ?= g++
CXXFLAGS ?= -std=c++11 -Wall -Wextra -O2

HEADER := ../smartwatch/protocol_parse.h
BIN    := test_protocol
MOTION := ../smartwatch/motion_algo.cpp ../smartwatch/motion_algo.h ../smartwatch/config.h

.PHONY: test lint clean

test: $(BIN) motion_replay
	./$(BIN)
	./motion_replay --selftest

$(BIN): test_protocol.cpp $(HEADER)
	$(CXX) $(CXXFLAGS) -o $@ test_protocol.cpp

# Step / raise-to-wake detectors on recorded sessions (tools/motion_tune.py).
motion_replay: motion_replay.cpp $(MOTION)
	$(CXX) $(CXXFLAGS) -I../smartwatch -o $@ motion_replay.cpp ../smartwatch/motion_algo.cpp

lint: test_protocol.cpp $(HEADER)
	$(CXX) $(CXXFLAGS) -fsyntax-only test_protocol.cpp

clean:
	rm -f $(BIN) motion_replay
