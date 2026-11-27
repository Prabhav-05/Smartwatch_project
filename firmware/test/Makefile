# Host unit tests for the pure firmware logic (no Arduino toolchain needed).
# Usage: make test

CXX      ?= g++
CXXFLAGS ?= -std=c++11 -Wall -Wextra -O2

HEADER := ../smartwatch/protocol_parse.h
BIN    := test_protocol
MOTION := ../smartwatch/motion_algo.cpp ../smartwatch/motion_algo.h ../smartwatch/config.h

.PHONY: test lint clean

test: $(BIN) motion_replay test_games test_stillness test_oled_power test_transport test_ota test_agenda_brightness test_usb_recovery
	./$(BIN)
	./motion_replay --selftest
	./test_games
	./test_stillness
	./test_oled_power
	./test_transport
	./test_ota
	./test_ota failed-health
	./test_agenda_brightness
	./test_usb_recovery

test_usb_recovery: test_usb_recovery.cpp ../smartwatch/usb_recovery_policy.h ../smartwatch/config.h
	$(CXX) $(CXXFLAGS) -o $@ test_usb_recovery.cpp

test_agenda_brightness: test_agenda_brightness.cpp ../smartwatch/agenda_store.h ../smartwatch/agenda_protocol.h ../smartwatch/brightness_policy.h ../smartwatch/brightness_hold.h $(HEADER)
	$(CXX) $(CXXFLAGS) -o $@ test_agenda_brightness.cpp

test_ota: test_ota.cpp ../smartwatch/ota.cpp ../smartwatch/ota.h $(wildcard ota_shim/* ota_shim/freertos/*)
	$(CXX) $(CXXFLAGS) -pthread -Iota_shim -o $@ test_ota.cpp ../smartwatch/ota.cpp

test_transport: test_transport.cpp $(HEADER) ../smartwatch/transport_protocol.h ../smartwatch/transport_validation.h ../smartwatch/media_peers.h ../smartwatch/agenda_protocol.h ../smartwatch/agenda_store.h
	$(CXX) $(CXXFLAGS) -o $@ test_transport.cpp

test_oled_power: test_oled_power.cpp ../smartwatch/oled_policy.h ../smartwatch/charge_policy.h
	$(CXX) $(CXXFLAGS) -o $@ test_oled_power.cpp

test_stillness: test_stillness.cpp ../smartwatch/motion_algo.h ../smartwatch/config.h
	$(CXX) $(CXXFLAGS) -o $@ test_stillness.cpp

test_games: test_games.cpp ../smartwatch/game_logic.cpp ../smartwatch/game_logic.h
	$(CXX) $(CXXFLAGS) -o $@ test_games.cpp ../smartwatch/game_logic.cpp

$(BIN): test_protocol.cpp $(HEADER)
	$(CXX) $(CXXFLAGS) -o $@ test_protocol.cpp

# Step / raise-to-wake detectors on recorded sessions (tools/motion_tune.py).
motion_replay: motion_replay.cpp $(MOTION)
	$(CXX) $(CXXFLAGS) -I../smartwatch -o $@ motion_replay.cpp ../smartwatch/motion_algo.cpp

lint: test_protocol.cpp $(HEADER)
	$(CXX) $(CXXFLAGS) -fsyntax-only test_protocol.cpp

clean:
	rm -f $(BIN) motion_replay test_games test_stillness test_oled_power test_transport test_ota test_agenda_brightness test_usb_recovery
