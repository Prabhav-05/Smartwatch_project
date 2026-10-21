# Render every watch screen to PNG on your computer — no watch needed.
#
#   make -C firmware/preview            # writes screens/*.png
#
# Uses the real firmware UI code (screen.cpp, icons.cpp, gfx.cpp, …) with the
# U8g2 C library, and a simulated SSD1327 that decodes the exact I2C bytes the
# watch would send. Edit a layout, run make, look at the PNG.
#
# U8G2 must point at the U8g2 library's src folder (installed by the Arduino
# Library Manager). The default is the macOS Arduino location.

U8G2    ?= $(HOME)/Documents/Arduino/libraries/U8g2/src
FW      := ../smartwatch
CC      ?= cc
CXX     ?= c++
PYTHON  ?= python3

UI_SRC  := $(FW)/screen.cpp $(FW)/icons.cpp $(FW)/gfx.cpp $(FW)/display.cpp \
           $(FW)/notifications.cpp $(FW)/phone_data.cpp $(FW)/timers.cpp
U8G2_C  := $(wildcard $(U8G2)/clib/*.c)
U8G2_O  := $(patsubst $(U8G2)/clib/%.c,obj/%.o,$(U8G2_C))

.PHONY: all clean
all: screens/watchfaces.png

obj/%.o: $(U8G2)/clib/%.c
	@mkdir -p obj
	$(CC) -O1 -c $< -I$(U8G2)/clib -o $@

obj/libu8g2.a: $(U8G2_O)
	ar rcs $@ $^

preview: harness.cpp $(UI_SRC) $(wildcard $(FW)/*.h) obj/libu8g2.a
	$(CXX) -std=c++17 -O1 -w -Ishim -I$(U8G2) -I$(FW) harness.cpp $(UI_SRC) obj/libu8g2.a -o $@

screens/watchfaces.png: preview sheet.py
	@mkdir -p out screens
	./preview
	$(PYTHON) sheet.py out screens/watchfaces.png 2 3 01_clock_digital 02_clock_minimal 03_clock_classic 04_clock_bold
	$(PYTHON) sheet.py out screens/pages.png 2 3 05_alerts 06_weather 07_steps 08_music 09_camera 11_find_ringing
	$(PYTHON) sheet.py out screens/states.png 3 2 01_clock_digital 07_steps 17_popup 18_toast 21_aod \
	    20_clock_disconnected 14_weather_empty 15_alerts_empty 16_music_none 10_camera_needuser \
	    13_steps_reset_armed 19_weather_imperial
	$(PYTHON) sheet.py out screens/batteries_aod.png 3 3 01_clock_digital 02_clock_minimal 04_clock_bold \
	    22_clock_charging_lowphone 23_classic_charging 12_find 21_aod 24_aod_steps 07_steps

clean:
	rm -rf obj out preview preview.exe
