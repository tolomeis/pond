# Pond DAW — Unified Build Shortcuts (Linux Desktop + M5Stack Cardputer ADV)
#
# Quick start:
#   make run                 Build & launch Linux desktop app (LVGL 9 + AMY)
#   make run SCALE=4         Launch at 4x pixel scale
#   make run VERBOSE=1       Launch with verbose diagnostics (-v)
#   make desktop             Build Linux desktop app only
#   make desktop-debug       Build Linux desktop app with Debug symbols (-g)
#   make appimage            Build portable Linux AppImage
#   make cardputer           Build Cardputer ADV ESP32-S3 firmware (pond.bin)
#   make upload              Build & flash Cardputer ADV over USB-C
#   make monitor             Open Cardputer ADV serial monitor (115200)
#   make all                 Build both Linux desktop & Cardputer ADV
#   make clean               Clean Linux desktop build artifacts

PIO ?= $(shell command -v pio 2>/dev/null || echo "$(HOME)/.platformio/penv/bin/pio")
JOBS ?= $(shell nproc 2>/dev/null || echo 4)
SCALE ?= 3
VERBOSE ?= 0

LINUX_BUILD := linux/build
LINUX_DEBUG_BUILD := linux/build-debug
RUN_ARGS := $(if $(filter 1 true yes,$(VERBOSE)),-v,)

.PHONY: help desktop run desktop-debug run-debug appimage cardputer esp32 upload monitor all clean clean-desktop clean-esp32

help:
	@echo "Pond DAW build targets:"
	@echo "  make run [SCALE=3] [VERBOSE=1]  Build & launch Linux desktop app"
	@echo "  make desktop                    Build Linux desktop app (Release)"
	@echo "  make desktop-debug              Build Linux desktop app (Debug / gdb)"
	@echo "  make run-debug                  Build & launch Debug desktop app (-v)"
	@echo "  make appimage                   Package portable Linux AppImage"
	@echo "  make cardputer  (or esp32)      Build Cardputer ADV firmware (pond.bin)"
	@echo "  make upload                     Flash Cardputer ADV over USB-C"
	@echo "  make monitor                    Serial monitor for Cardputer ADV"
	@echo "  make all                        Build both Linux desktop & Cardputer ADV"
	@echo "  make clean                      Remove Linux build directories"

$(LINUX_BUILD)/CMakeCache.txt: linux/CMakeLists.txt linux/lv_conf.h
	cmake -S linux -B $(LINUX_BUILD) -DCMAKE_BUILD_TYPE=Release

desktop: $(LINUX_BUILD)/CMakeCache.txt
	cmake --build $(LINUX_BUILD) -j$(JOBS)

run: desktop
	POND_SCALE=$(SCALE) ./$(LINUX_BUILD)/pond-desktop $(RUN_ARGS)

$(LINUX_DEBUG_BUILD)/CMakeCache.txt: linux/CMakeLists.txt linux/lv_conf.h
	cmake -S linux -B $(LINUX_DEBUG_BUILD) -DCMAKE_BUILD_TYPE=Debug

desktop-debug: $(LINUX_DEBUG_BUILD)/CMakeCache.txt
	cmake --build $(LINUX_DEBUG_BUILD) -j$(JOBS)

run-debug: desktop-debug
	POND_SCALE=$(SCALE) ./$(LINUX_DEBUG_BUILD)/pond-desktop -v

appimage:
	./linux/scripts/build_appimage.sh

cardputer esp32:
	"$(PIO)" run -e m5stack-cardputer

upload:
	"$(PIO)" run -e m5stack-cardputer -t upload

monitor:
	"$(PIO)" device monitor -e m5stack-cardputer

all: desktop cardputer

clean-desktop clean:
	rm -rf $(LINUX_BUILD) $(LINUX_DEBUG_BUILD) linux/build-appimage/pond

clean-esp32:
	"$(PIO)" run -e m5stack-cardputer -t clean
