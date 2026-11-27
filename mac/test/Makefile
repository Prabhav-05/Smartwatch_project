DEVELOPER_DIR ?= /Library/Developer/CommandLineTools
export DEVELOPER_DIR
BUILD_DIR ?= /tmp/smartwatch-mac-tests
SOURCES := ../SmartWatchMac/WatchBLEManager.swift ../SmartWatchMac/MediaMonitor.swift ../SmartWatchMac/MediaRemote.swift

.PHONY: test
test:
	mkdir -p $(BUILD_DIR)
	swiftc -parse-as-library -warnings-as-errors -module-cache-path $(BUILD_DIR)/ModuleCache $(SOURCES) Tests.swift -framework AppKit -framework CoreBluetooth -framework Foundation -o $(BUILD_DIR)/tests
	$(BUILD_DIR)/tests
