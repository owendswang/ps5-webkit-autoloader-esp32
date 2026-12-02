SHELL := /bin/bash
.SHELLFLAGS := -e -o pipefail -c
.ONESHELL:
.NOTPARALLEL:
.DEFAULT_GOAL := all

PROJECT_DIR := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
PROJECT_NAME := esp32-arduino
SOURCE_DATA_DIR := $(PROJECT_DIR)/autoloader
MINIFIED_DATA_DIR := $(PROJECT_DIR)/autoloader.mini
DATA_DIR := $(PROJECT_DIR)/data
BUILD_DIR := $(PROJECT_DIR)/build
SERVER_CERT := $(PROJECT_DIR)/server.crt
SERVER_KEY := $(PROJECT_DIR)/server.key
SERVER_HEADER := $(PROJECT_DIR)/server_certs.h
CERT_EMBEDDER := $(PROJECT_DIR)/embed_cert.py
DATA_PREPARER := $(PROJECT_DIR)/prepare-data.sh
COMMON_BUILD_DIR := $(BUILD_DIR)/common
PICO_BUILD_DIR := $(BUILD_DIR)/pico
S2_BUILD_DIR := $(BUILD_DIR)/s2
S3_BUILD_DIR := $(BUILD_DIR)/s3
S3_LCD_BUILD_DIR := $(BUILD_DIR)/s3-lcd
USB_DEBUG ?= 0
SD_USB_MSC ?= 1
ifeq ($(SD_USB_MSC),0)
S3_SD_SUFFIX := -no-usb
else ifneq ($(SD_USB_MSC),1)
$(error SD_USB_MSC must be 0 or 1)
endif
ifeq ($(USB_DEBUG),1)
S3_SD_SUFFIX := $(S3_SD_SUFFIX)-debug
endif
S3_SD_BUILD_DIR := $(BUILD_DIR)/s3-sd$(S3_SD_SUFFIX)
S3_LCD_SD_BUILD_DIR := $(BUILD_DIR)/s3-lcd-sd$(S3_SD_SUFFIX)
C3_BUILD_DIR := $(BUILD_DIR)/c3
ESP8266_BUILD_DIR := $(BUILD_DIR)/8266
ESP8266_SKETCH_DIR := $(ESP8266_BUILD_DIR)/sketch/esp8266-arduino
PICO_SKETCH_DIR := $(PICO_BUILD_DIR)/sketch/$(PROJECT_NAME)
S2_SKETCH_DIR := $(S2_BUILD_DIR)/sketch/$(PROJECT_NAME)
C3_SKETCH_DIR := $(C3_BUILD_DIR)/sketch/$(PROJECT_NAME)
PICO_8M_BUILD_DIR := $(BUILD_DIR)/pico-8m
PICO_8M_SKETCH_DIR := $(PICO_8M_BUILD_DIR)/sketch/$(PROJECT_NAME)
PICO_8M_OUTPUT_DIR := $(PICO_8M_BUILD_DIR)/output

ARDUINO_DATA_DIR := $(HOME)/.arduino15-esp32-2
ARDUINO_CONFIG := $(HOME)/.arduino15/arduino-cli-esp32-2.yaml
ARDUINO_ROOT := $(ARDUINO_DATA_DIR)/packages/esp32
ESP8266_ROOT := $(ARDUINO_DATA_DIR)/packages/esp8266
ARDUINO_CLI := arduino-cli --config-file $(ARDUINO_CONFIG)
CORE_VERSION := 2.0.11
CORE_DIR := $(ARDUINO_ROOT)/hardware/esp32/$(CORE_VERSION)
DNS_LIBRARY := $(BUILD_DIR)/dns-library
DNS_LIBRARY_STAMP := $(DNS_LIBRARY)/.ready
DNS_LIBRARY_ARG := --library "$(DNS_LIBRARY)"
ESP8266_CORE_VERSION ?= 3.1.2
ESP8266_CORE_DIR := $(ESP8266_ROOT)/hardware/esp8266/$(ESP8266_CORE_VERSION)
ESPTOOL := $(ARDUINO_ROOT)/tools/esptool_py/4.5.1/esptool.py
ESP8266_ESPTOOL := $(ESPTOOL)
ESP8266_MKLITTLEFS := $(ESP8266_ROOT)/tools/mklittlefs/3.1.0-gcc10.3-e5f9fec/mklittlefs
PARTITION_TOOL := $(CORE_DIR)/tools/gen_esp32part.py
#LITTLEFS_TOOL := $(shell find "$(ARDUINO_ROOT)/tools" -name mklittlefs -type f 2>/dev/null | head -n1)
LITTLEFS_TOOL := $(PROJECT_DIR)/mklittlefs/mklittlefs

ifeq ($(USB_DEBUG),1)
DEBUG_LEVEL := verbose
S2_USB_OPTIONS := CDCOnBoot=cdc
S3_USB_OPTIONS := USBMode=hwcdc,CDCOnBoot=cdc
C3_USB_OPTIONS := CDCOnBoot=cdc
else
DEBUG_LEVEL := none
S2_USB_OPTIONS := CDCOnBoot=default
S3_USB_OPTIONS := USBMode=default,CDCOnBoot=default
C3_USB_OPTIONS := CDCOnBoot=default
endif
USB_DEBUG_FLAG := -DUSB_DEBUG=$(USB_DEBUG)
WIFI_ACTIVITY_LINK_FLAGS := -Wl,--wrap=esp_netif_receive,--wrap=esp_netif_transmit_wrap
ifeq ($(USB_DEBUG),1)
S2_TLS_DEBUG_LINK_FLAGS := -Wl,--wrap=esp_tls_server_session_create
endif
PICO_FQBN := esp32:esp32:esp32:CPUFreq=240,FlashFreq=40,FlashMode=dio,FlashSize=4M,DebugLevel=$(DEBUG_LEVEL),PSRAM=disabled
S2_FQBN := esp32:esp32:esp32s2:$(S2_USB_OPTIONS),MSCOnBoot=default,DFUOnBoot=default,UploadMode=default,CPUFreq=240,FlashFreq=40,FlashMode=dio,FlashSize=4M,DebugLevel=$(DEBUG_LEVEL),PSRAM=disabled
S3_FQBN := esp32:esp32:esp32s3:$(S3_USB_OPTIONS),MSCOnBoot=default,DFUOnBoot=default,UploadMode=default,CPUFreq=240,FlashMode=dio,FlashSize=4M,DebugLevel=$(DEBUG_LEVEL),PSRAM=disabled
PICO_8M_FQBN := esp32:esp32:esp32:CPUFreq=240,FlashFreq=40,FlashMode=dio,FlashSize=8M,DebugLevel=$(DEBUG_LEVEL),PSRAM=disabled
C3_FQBN := esp32:esp32:esp32c3:$(C3_USB_OPTIONS),CPUFreq=160,FlashFreq=40,FlashMode=dio,FlashSize=4M,DebugLevel=$(DEBUG_LEVEL)
ESP8266_FQBN := esp8266:esp8266:generic:eesz=4M3M,FlashMode=dout,FlashFreq=40,xtal=80,CrystalFreq=26,baud=921600,ssl=all,mmu=3232,non32xfer=fast,vt=flash,exception=disabled,stacksmash=disabled,ip=lm2f,sdk=nonosdk_190703,lvl=None____,dbg=Disabled,wipe=none,led=2

FLASH_SIZE := 4194304
APP_PARTITION_SIZE := 1048576
LITTLEFS_SIZE := 0x2F0000
LITTLEFS_OFFSET := 0x110000
PICO_8M_FLASH_SIZE := 8388608
PICO_8M_APP_PARTITION_SIZE := 1572864
PICO_8M_LITTLEFS_SIZE := 0x660000
PICO_8M_LITTLEFS_OFFSET := 0x190000

LITTLEFS_IMAGE := $(COMMON_BUILD_DIR)/$(PROJECT_NAME).littlefs.bin
PICO_APP := $(PICO_BUILD_DIR)/$(PROJECT_NAME).ino.bin
PICO_BOOTLOADER := $(PICO_BUILD_DIR)/$(PROJECT_NAME).ino.bootloader.bin
PICO_PARTITIONS := $(PICO_BUILD_DIR)/$(PROJECT_NAME).ino.partitions.bin
PICO_MERGED := $(PICO_BUILD_DIR)/$(PROJECT_NAME).pico.merged.bin
S2_APP := $(S2_BUILD_DIR)/$(PROJECT_NAME).ino.bin
S2_BOOTLOADER := $(S2_BUILD_DIR)/$(PROJECT_NAME).ino.bootloader.bin
S2_PARTITIONS := $(S2_BUILD_DIR)/$(PROJECT_NAME).ino.partitions.bin
S2_MERGED := $(S2_BUILD_DIR)/$(PROJECT_NAME).s2.merged.bin
S3_APP := $(S3_BUILD_DIR)/$(PROJECT_NAME).ino.bin
S3_MERGED := $(S3_BUILD_DIR)/$(PROJECT_NAME).s3.merged.bin
S3_LCD_APP := $(S3_LCD_BUILD_DIR)/$(PROJECT_NAME).ino.bin
S3_LCD_MERGED := $(S3_LCD_BUILD_DIR)/$(PROJECT_NAME).s3-lcd.merged.bin
S3_LCD_HEADERS := $(PROJECT_DIR)/s3-lcd.h $(PROJECT_DIR)/s3-lcd-ui.h
S3_SD_APP := $(S3_SD_BUILD_DIR)/$(PROJECT_NAME).ino.bin
S3_SD_MERGED := $(S3_SD_BUILD_DIR)/$(PROJECT_NAME).s3-sd.merged.bin
S3_LCD_SD_APP := $(S3_LCD_SD_BUILD_DIR)/$(PROJECT_NAME).ino.bin
S3_LCD_SD_MERGED := $(S3_LCD_SD_BUILD_DIR)/$(PROJECT_NAME).s3-lcd-sd.merged.bin
S3_SD_HEADER := $(PROJECT_DIR)/s3-sd.h
S3_FATFS_DIR := $(PROJECT_DIR)/libraries/S3FatFs
S3_FATFS_FILES := $(wildcard $(S3_FATFS_DIR)/src/*) $(S3_FATFS_DIR)/library.properties
PICO_8M_LITTLEFS_IMAGE := $(PICO_8M_BUILD_DIR)/$(PROJECT_NAME).littlefs.bin
PICO_8M_APP := $(PICO_8M_OUTPUT_DIR)/$(PROJECT_NAME).ino.bin
PICO_8M_BOOTLOADER := $(PICO_8M_OUTPUT_DIR)/$(PROJECT_NAME).ino.bootloader.bin
PICO_8M_PARTITIONS := $(PICO_8M_OUTPUT_DIR)/$(PROJECT_NAME).ino.partitions.bin
PICO_8M_MERGED := $(PICO_8M_BUILD_DIR)/$(PROJECT_NAME).pico-8m.merged.bin
C3_APP := $(C3_BUILD_DIR)/$(PROJECT_NAME).ino.bin
C3_BOOTLOADER := $(C3_BUILD_DIR)/$(PROJECT_NAME).ino.bootloader.bin
C3_PARTITIONS := $(C3_BUILD_DIR)/$(PROJECT_NAME).ino.partitions.bin
C3_MERGED := $(C3_BUILD_DIR)/$(PROJECT_NAME).c3.merged.bin
ESP8266_APP := $(ESP8266_BUILD_DIR)/output/esp8266-arduino.ino.bin
ESP8266_LITTLEFS_IMAGE := $(ESP8266_BUILD_DIR)/esp8266-arduino.littlefs.bin
ESP8266_MERGED := $(ESP8266_BUILD_DIR)/esp8266-arduino.esp12f.merged.bin
ESP8266_FLASH_SIZE := 4194304
ESP8266_LITTLEFS_SIZE := 0x2FA000
ESP8266_LITTLEFS_OFFSET := 0x100000

.PHONY: all debug debug-s2 pico pico-8m s2 s3 s3-lcd s3-sd s3-lcd-sd c3 8266 littlefs datadir minimize check check-minimize check-data check-littlefs check-8266 clean FORCE

all: check $(PICO_MERGED) $(S2_MERGED) $(S3_MERGED) $(C3_MERGED)
	@echo
	echo "Build complete:"
	ls -lh "$(PICO_MERGED)" "$(S2_MERGED)" $(S3_MERGED) $(C3_MERGED) "$(LITTLEFS_IMAGE)"

debug:
	@$(MAKE) USB_DEBUG=1 BUILD_DIR="$(PROJECT_DIR)/build/debug" all

debug-s2:
	@$(MAKE) USB_DEBUG=1 BUILD_DIR="$(PROJECT_DIR)/build/debug" s2

pico: check $(PICO_MERGED)
	@ls -lh "$(PICO_MERGED)"

pico-8m: check $(PICO_8M_MERGED)
	@ls -lh "$(PICO_8M_MERGED)" "$(PICO_8M_LITTLEFS_IMAGE)"

s2: check $(S2_MERGED)
	@ls -lh "$(S2_MERGED)"

s3: check $(S3_MERGED)
	@ls -lh "$(S3_MERGED)"

s3-lcd: check $(S3_LCD_MERGED)
	@ls -lh "$(S3_LCD_MERGED)"

s3-sd: check $(S3_SD_MERGED)
	@ls -lh "$(S3_SD_MERGED)"

s3-lcd-sd: check $(S3_LCD_SD_MERGED)
	@ls -lh "$(S3_LCD_SD_MERGED)"

c3: check $(C3_MERGED)
	@ls -lh "$(C3_MERGED)"

8266: check-8266 $(ESP8266_MERGED)
	@ls -lh "$(ESP8266_MERGED)" "$(ESP8266_LITTLEFS_IMAGE)"

littlefs: check-littlefs $(LITTLEFS_IMAGE)
	@ls -lh "$(LITTLEFS_IMAGE)"

minimize: check-minimize FORCE
	@"$(DATA_PREPARER)" minimize "$(SOURCE_DATA_DIR)" "$(MINIFIED_DATA_DIR)"
	du -sh "$(MINIFIED_DATA_DIR)"

datadir: check-data minimize FORCE
	@"$(DATA_PREPARER)" datadir "$(MINIFIED_DATA_DIR)" "$(DATA_DIR)"
	du -sh "$(DATA_DIR)"

check-minimize:
	@missing=0
	for tool in terser cleancss html-minifier-terser jq svgo; do
		if ! command -v "$$tool" >/dev/null 2>&1; then
			echo "Error: $$tool is required (run ./install-deps.sh)" >&2
			missing=1
		fi
	done
	test "$$missing" -eq 0
	test -x "$(DATA_PREPARER)" || { echo "Error: $(DATA_PREPARER) is not executable" >&2; exit 1; }
	test -d "$(SOURCE_DATA_DIR)" || { echo "Error: $(SOURCE_DATA_DIR) was not found" >&2; exit 1; }

check-data:
	@command -v gzip >/dev/null 2>&1 || { echo "Error: gzip is required (run ./install-deps.sh)" >&2; exit 1; }
	test -x "$(DATA_PREPARER)" || { echo "Error: $(DATA_PREPARER) is not executable" >&2; exit 1; }

check-littlefs: check-data
	@test -x "$(LITTLEFS_TOOL)" || { echo "Error: mklittlefs was not found" >&2; exit 1; }

check: check-littlefs
	@command -v $(ARDUINO_CLI) >/dev/null
	command -v openssl >/dev/null
	command -v python3 >/dev/null
	test -d "$(CORE_DIR)" || { echo "Error: esp32:esp32@$(CORE_VERSION) is not installed" >&2; exit 1; }
	test -f "$(ESPTOOL)" || { echo "Error: $(ESPTOOL) was not found" >&2; exit 1; }
	test -f "$(PARTITION_TOOL)" || { echo "Error: $(PARTITION_TOOL) was not found" >&2; exit 1; }
	test -f "$(PROJECT_DIR)/$(PROJECT_NAME).ino"

check-8266: check-data
	@command -v $(ARDUINO_CLI) >/dev/null
	command -v python3 >/dev/null
	test -d "$(ESP8266_CORE_DIR)" || { echo "Error: esp8266:esp8266@$(ESP8266_CORE_VERSION) is not installed" >&2; exit 1; }
	test -f "$(ESP8266_ESPTOOL)" || { echo "Error: ESP8266 esptool was not found" >&2; exit 1; }
	test -x "$(ESP8266_MKLITTLEFS)" || { echo "Error: ESP8266 mklittlefs was not found" >&2; exit 1; }
	test -f "$(PROJECT_DIR)/esp8266-arduino.ino"
	test -f "$(PROJECT_DIR)/server_certs.h"

$(SERVER_CERT) $(SERVER_KEY) &:
	@echo "Generating a self-signed HTTPS certificate..."
	openssl ecparam -name prime256v1 \
		-genkey \
		-noout \
		-out "$(SERVER_KEY)"
	openssl req -new -x509 \
		-sha256 \
		-days 3650 \
		-key "$(SERVER_KEY)" \
		-out "$(SERVER_CERT)" \
		-subj "/CN=manuals.playstation.net" \
		-addext "subjectAltName=DNS:manuals.playstation.net,IP:192.168.4.1"
	chmod 600 "$(SERVER_KEY)"

#$(SERVER_CERT) $(SERVER_KEY) &:
#	@echo "Generating a self-signed HTTPS certificate..."
#	openssl req -x509 -newkey rsa:2048 -nodes \
#		-keyout "$(SERVER_KEY)" \
#		-out "$(SERVER_CERT)" \
#  	-days 3650 \
#  	-subj "/CN=manuals.playstation.net" \
#  	-addext "subjectAltName=DNS:manuals.playstation.net,IP:192.168.4.1"
#	chmod 600 "$(SERVER_KEY)"

$(SERVER_HEADER): $(SERVER_CERT) $(SERVER_KEY) $(CERT_EMBEDDER)
	@python3 "$(CERT_EMBEDDER)" "$(SERVER_CERT)" "$(SERVER_KEY)" "$(SERVER_HEADER)"

$(DNS_LIBRARY_STAMP): $(CORE_DIR)/libraries/DNSServer/src/DNSServer.cpp $(CORE_DIR)/libraries/DNSServer/src/DNSServer.h $(PROJECT_DIR)/prepare-dns-library.py Makefile
	@python3 "$(PROJECT_DIR)/prepare-dns-library.py" "$(CORE_DIR)/libraries/DNSServer" "$(DNS_LIBRARY)"

$(PICO_APP): $(PROJECT_DIR)/$(PROJECT_NAME).ino $(SERVER_HEADER) $(PROJECT_DIR)/partitions.csv Makefile $(DNS_LIBRARY_STAMP)
	@rm -rf "$(PICO_SKETCH_DIR)"
	mkdir -p "$(PICO_SKETCH_DIR)"
	cp "$(PROJECT_DIR)/$(PROJECT_NAME).ino" "$(SERVER_HEADER)" "$(PICO_SKETCH_DIR)/"
	cp "$(PROJECT_DIR)/partitions.csv" "$(PICO_SKETCH_DIR)/"
	$(ARDUINO_CLI) compile \
	    $(DNS_LIBRARY_ARG) \
	    --fqbn "$(PICO_FQBN)" \
	    --build-property "compiler.cpp.extra_flags=-DLED_PIN=10 -DLED_ON_LEVEL=HIGH" \
	    --build-property "compiler.c.elf.extra_flags=$(WIFI_ACTIVITY_LINK_FLAGS)" \
	    --output-dir "$(PICO_BUILD_DIR)" \
	    --build-property "build.partitions=partitions" \
	    --build-property "build.filesystem=littlefs" \
	    "$(PICO_SKETCH_DIR)"
	size=$$(stat -c %s "$(PICO_APP)")
	test "$$size" -le "$(APP_PARTITION_SIZE)" || { echo "Error: Pico application exceeds the 1 MB partition: $$size bytes" >&2; exit 1; }

$(S2_APP): $(PROJECT_DIR)/$(PROJECT_NAME).ino $(SERVER_HEADER) $(PROJECT_DIR)/partitions.csv Makefile $(DNS_LIBRARY_STAMP)
	@rm -rf "$(S2_SKETCH_DIR)"
	mkdir -p "$(S2_SKETCH_DIR)"
	cp "$(PROJECT_DIR)/$(PROJECT_NAME).ino" "$(SERVER_HEADER)" "$(S2_SKETCH_DIR)/"
	cp "$(PROJECT_DIR)/partitions.csv" "$(S2_SKETCH_DIR)/"
	$(ARDUINO_CLI) compile \
	    $(DNS_LIBRARY_ARG) \
	    --fqbn "$(S2_FQBN)" \
	    --build-property "compiler.cpp.extra_flags=-DLED_PIN=17 $(USB_DEBUG_FLAG)" \
	    --build-property "compiler.c.elf.extra_flags=$(WIFI_ACTIVITY_LINK_FLAGS) $(S2_TLS_DEBUG_LINK_FLAGS)" \
	    --output-dir "$(S2_BUILD_DIR)" \
	    --build-property "build.partitions=partitions" \
	    --build-property "build.filesystem=littlefs" \
	    "$(S2_SKETCH_DIR)"
	size=$$(stat -c %s "$(S2_APP)")
	test "$$size" -le "$(APP_PARTITION_SIZE)" || { echo "Error: S2 application exceeds the 1 MB partition: $$size bytes" >&2; exit 1; }

$(S3_LCD_APP) $(S3_LCD_SD_APP): private S3_BOARD_FLAGS += -DS3_LCD
$(S3_LCD_APP) $(S3_LCD_SD_APP): private S3_BOARD_HEADERS += $(foreach header,$(S3_LCD_HEADERS),"$(header)")
$(S3_LCD_APP) $(S3_LCD_SD_APP): private S3_BOARD_LINK := --build-property "compiler.c.elf.extra_flags=$(WIFI_ACTIVITY_LINK_FLAGS)"
$(S3_LCD_APP) $(S3_LCD_SD_APP): $(S3_LCD_HEADERS)

$(S3_SD_APP) $(S3_LCD_SD_APP): private S3_BOARD_FLAGS += -DS3_SD -DSD_USB_MSC=$(SD_USB_MSC)
$(S3_SD_APP) $(S3_LCD_SD_APP): private S3_BOARD_HEADERS += "$(S3_SD_HEADER)"
$(S3_SD_APP) $(S3_LCD_SD_APP): private S3_BOARD_LIBRARIES := --library "$(S3_FATFS_DIR)"
$(S3_SD_APP) $(S3_LCD_SD_APP): $(S3_SD_HEADER) $(S3_FATFS_FILES)

$(S3_APP) $(S3_LCD_APP) $(S3_SD_APP) $(S3_LCD_SD_APP): $(PROJECT_DIR)/$(PROJECT_NAME).ino $(SERVER_HEADER) $(PROJECT_DIR)/partitions.csv Makefile $(DNS_LIBRARY_STAMP)
	@sketch_dir="$(@D)/sketch/$(PROJECT_NAME)"
	rm -rf "$$sketch_dir"
	mkdir -p "$$sketch_dir"
	cp "$(PROJECT_DIR)/$(PROJECT_NAME).ino" "$(SERVER_HEADER)" $(S3_BOARD_HEADERS) "$$sketch_dir/"
	cp "$(PROJECT_DIR)/partitions.csv" "$$sketch_dir/"
	$(ARDUINO_CLI) compile \
	    $(DNS_LIBRARY_ARG) \
	    --fqbn "$(S3_FQBN)" \
	    $(S3_BOARD_LIBRARIES) \
	    --build-property "compiler.cpp.extra_flags=$(USB_DEBUG_FLAG) $(S3_BOARD_FLAGS)" \
	    $(S3_BOARD_LINK) \
	    --output-dir "$(@D)" \
	    --build-property "build.partitions=partitions" \
	    --build-property "build.filesystem=littlefs" \
	    "$$sketch_dir"
	size=$$(stat -c %s "$@")
	test "$$size" -le "$(APP_PARTITION_SIZE)" || { echo "Error: $(@F) exceeds the 1 MB partition: $$size bytes" >&2; exit 1; }

$(PICO_8M_APP): $(PROJECT_DIR)/$(PROJECT_NAME).ino $(SERVER_HEADER) $(PROJECT_DIR)/partitions-8m.csv Makefile $(DNS_LIBRARY_STAMP)
	@rm -rf "$(PICO_8M_SKETCH_DIR)" "$(PICO_8M_OUTPUT_DIR)"
	mkdir -p "$(PICO_8M_SKETCH_DIR)" "$(PICO_8M_OUTPUT_DIR)"
	cp "$(PROJECT_DIR)/$(PROJECT_NAME).ino" "$(SERVER_HEADER)" "$(PICO_8M_SKETCH_DIR)/"
	cp "$(PROJECT_DIR)/partitions-8m.csv" "$(PICO_8M_SKETCH_DIR)/partitions.csv"
	$(ARDUINO_CLI) compile \
	    $(DNS_LIBRARY_ARG) \
	    --fqbn "$(PICO_8M_FQBN)" \
	    --build-property "compiler.cpp.extra_flags=-DLED_PIN=10" \
	    --build-property "compiler.c.elf.extra_flags=$(WIFI_ACTIVITY_LINK_FLAGS)" \
	    --output-dir "$(PICO_8M_OUTPUT_DIR)" \
	    --build-property "build.partitions=partitions" \
	    --build-property "build.filesystem=littlefs" \
	    "$(PICO_8M_SKETCH_DIR)"
	size=$$(stat -c %s "$(PICO_8M_APP)")
	test "$$size" -le "$(PICO_8M_APP_PARTITION_SIZE)" || { echo "Error: Pico 8 MB application exceeds the 1.5 MB partition: $$size bytes" >&2; exit 1; }

$(C3_APP): $(PROJECT_DIR)/$(PROJECT_NAME).ino $(SERVER_HEADER) $(PROJECT_DIR)/partitions.csv Makefile $(DNS_LIBRARY_STAMP)
	@rm -rf "$(C3_SKETCH_DIR)"
	mkdir -p "$(C3_SKETCH_DIR)"
	cp "$(PROJECT_DIR)/$(PROJECT_NAME).ino" "$(SERVER_HEADER)" "$(C3_SKETCH_DIR)/"
	cp "$(PROJECT_DIR)/partitions.csv" "$(C3_SKETCH_DIR)/"
	$(ARDUINO_CLI) compile \
	    $(DNS_LIBRARY_ARG) \
	    --fqbn "$(C3_FQBN)" \
	    --build-property "compiler.cpp.extra_flags=$(USB_DEBUG_FLAG)" \
	    --output-dir "$(C3_BUILD_DIR)" \
	    --build-property "build.partitions=partitions" \
	    --build-property "build.filesystem=littlefs" \
	    "$(C3_SKETCH_DIR)"
	size=$$(stat -c %s "$(C3_APP)")
	test "$$size" -le "$(APP_PARTITION_SIZE)" || { echo "Error: C3 application exceeds the 1 MB partition: $$size bytes" >&2; exit 1; }

$(ESP8266_APP): $(PROJECT_DIR)/esp8266-arduino.ino $(SERVER_HEADER) Makefile
	@rm -rf "$(ESP8266_SKETCH_DIR)" "$(ESP8266_BUILD_DIR)/output"
	mkdir -p "$(ESP8266_SKETCH_DIR)" "$(ESP8266_BUILD_DIR)/output"
	cp "$(PROJECT_DIR)/esp8266-arduino.ino" "$(PROJECT_DIR)/server_certs.h" "$(ESP8266_SKETCH_DIR)/"
	$(ARDUINO_CLI) compile --fqbn "$(ESP8266_FQBN)" --output-dir "$(ESP8266_BUILD_DIR)/output" "$(ESP8266_SKETCH_DIR)"
	size=$$(stat -c %s "$(ESP8266_APP)")
	test "$$size" -le 1044464 || { echo "Error: ESP8266 application exceeds the 4M3M sketch area: $$size bytes" >&2; exit 1; }

$(ESP8266_LITTLEFS_IMAGE): datadir
	@mkdir -p "$(ESP8266_BUILD_DIR)"
	"$(ESP8266_MKLITTLEFS)" -c "$(DATA_DIR)" -p 256 -b 8192 -s "$(ESP8266_LITTLEFS_SIZE)" "$(ESP8266_LITTLEFS_IMAGE)"

$(ESP8266_MERGED): $(ESP8266_APP) $(ESP8266_LITTLEFS_IMAGE)
	@python3 "$(ESP8266_ESPTOOL)" --chip esp8266 merge_bin -o "$(ESP8266_MERGED)" --flash_mode dout --flash_freq 40m --flash_size 4MB 0x0000 "$(ESP8266_APP)" "$(ESP8266_LITTLEFS_OFFSET)" "$(ESP8266_LITTLEFS_IMAGE)"
	size=$$(stat -c %s "$(ESP8266_MERGED)")
	test "$$size" -le "$(ESP8266_FLASH_SIZE)" || { echo "Error: ESP8266 image exceeds 4 MB: $$size bytes" >&2; exit 1; }
	if [ "$$size" -lt "$(ESP8266_FLASH_SIZE)" ]; then
		padding=$$(($(ESP8266_FLASH_SIZE) - size))
		head -c "$$padding" /dev/zero | tr '\000' '\377' >> "$(ESP8266_MERGED)"
	fi
	test "$$(stat -c %s "$(ESP8266_MERGED)")" -eq "$(ESP8266_FLASH_SIZE)"

$(LITTLEFS_IMAGE): datadir
	@echo
	echo "Creating shared LittleFS image..."
	mkdir -p "$(COMMON_BUILD_DIR)"
	"$(LITTLEFS_TOOL)" \
	    -c "$(DATA_DIR)" \
	    -p 256 \
	    -b 4096 \
	    -s "$(LITTLEFS_SIZE)" \
	    "$(LITTLEFS_IMAGE)"

$(PICO_MERGED): $(PICO_APP) $(LITTLEFS_IMAGE)
	@python3 "$(ESPTOOL)" \
	    --chip esp32 \
	    merge_bin \
	    -o "$(PICO_MERGED)" \
	    --flash_mode dio \
	    --flash_freq 40m \
	    --flash_size 4MB \
	    0x1000 "$(PICO_BOOTLOADER)" \
	    0x8000 "$(PICO_PARTITIONS)" \
	    0x10000 "$(PICO_APP)" \
	    "$(LITTLEFS_OFFSET)" "$(LITTLEFS_IMAGE)"
	size=$$(stat -c %s "$(PICO_MERGED)")
	test "$$size" -le "$(FLASH_SIZE)" || { echo "Error: Pico image exceeds 4 MB: $$size bytes" >&2; exit 1; }
	if [ "$$size" -lt "$(FLASH_SIZE)" ]; then
	    padding=$$(($(FLASH_SIZE) - size))
	    head -c "$$padding" /dev/zero | tr '\000' '\377' >> "$(PICO_MERGED)"
	fi
	test "$$(stat -c %s "$(PICO_MERGED)")" -eq "$(FLASH_SIZE)"

$(S2_MERGED): $(S2_APP) $(LITTLEFS_IMAGE)
	@python3 "$(ESPTOOL)" \
	    --chip esp32s2 \
	    merge_bin \
	    -o "$(S2_MERGED)" \
	    --flash_mode dio \
	    --flash_freq 40m \
	    --flash_size 4MB \
	    0x1000 "$(S2_BOOTLOADER)" \
	    0x8000 "$(S2_PARTITIONS)" \
	    0x10000 "$(S2_APP)" \
	    "$(LITTLEFS_OFFSET)" "$(LITTLEFS_IMAGE)"
	size=$$(stat -c %s "$(S2_MERGED)")
	test "$$size" -le "$(FLASH_SIZE)" || { echo "Error: S2 image exceeds 4 MB: $$size bytes" >&2; exit 1; }
	if [ "$$size" -lt "$(FLASH_SIZE)" ]; then
	    padding=$$(($(FLASH_SIZE) - size))
	    head -c "$$padding" /dev/zero | tr '\000' '\377' >> "$(S2_MERGED)"
	fi
	test "$$(stat -c %s "$(S2_MERGED)")" -eq "$(FLASH_SIZE)"

$(S3_MERGED): $(S3_APP)
$(S3_LCD_MERGED): $(S3_LCD_APP)
$(S3_SD_MERGED): $(S3_SD_APP)
$(S3_LCD_SD_MERGED): $(S3_LCD_SD_APP)

$(S3_MERGED) $(S3_LCD_MERGED) $(S3_SD_MERGED) $(S3_LCD_SD_MERGED): $(LITTLEFS_IMAGE)
	@python3 "$(ESPTOOL)" \
	    --chip esp32s3 \
	    merge_bin \
	    -o "$@" \
	    --flash_mode dio \
	    --flash_freq 80m \
	    --flash_size 4MB \
	    0x0 "$(@D)/$(PROJECT_NAME).ino.bootloader.bin" \
	    0x8000 "$(@D)/$(PROJECT_NAME).ino.partitions.bin" \
	    0x10000 "$(@D)/$(PROJECT_NAME).ino.bin" \
	    "$(LITTLEFS_OFFSET)" "$(LITTLEFS_IMAGE)"
	size=$$(stat -c %s "$@")
	test "$$size" -le "$(FLASH_SIZE)" || { echo "Error: $(@F) exceeds 4 MB: $$size bytes" >&2; exit 1; }
	if [ "$$size" -lt "$(FLASH_SIZE)" ]; then
	    padding=$$(($(FLASH_SIZE) - size))
	    head -c "$$padding" /dev/zero | tr '\000' '\377' >> "$@"
	fi
	test "$$(stat -c %s "$@")" -eq "$(FLASH_SIZE)"

$(C3_MERGED): $(C3_APP) $(LITTLEFS_IMAGE)
	@python3 "$(ESPTOOL)" \
	    --chip esp32c3 \
	    merge_bin \
	    -o "$(C3_MERGED)" \
	    --flash_mode dio \
	    --flash_freq 40m \
	    --flash_size 4MB \
	    0x0 "$(C3_BOOTLOADER)" \
	    0x8000 "$(C3_PARTITIONS)" \
	    0x10000 "$(C3_APP)" \
	    "$(LITTLEFS_OFFSET)" "$(LITTLEFS_IMAGE)"
	size=$$(stat -c %s "$(C3_MERGED)")
	test "$$size" -le "$(FLASH_SIZE)" || { echo "Error: C3 image exceeds 4 MB: $$size bytes" >&2; exit 1; }
	if [ "$$size" -lt "$(FLASH_SIZE)" ]; then
	    padding=$$(($(FLASH_SIZE) - size))
	    head -c "$$padding" /dev/zero | tr '\000' '\377' >> "$(C3_MERGED)"
	fi
	test "$$(stat -c %s "$(C3_MERGED)")" -eq "$(FLASH_SIZE)"

$(PICO_8M_LITTLEFS_IMAGE): datadir
	@echo
	echo "Creating Pico 8 MB LittleFS image..."
	mkdir -p "$(PICO_8M_BUILD_DIR)"
	"$(LITTLEFS_TOOL)" \
	    -c "$(DATA_DIR)" \
	    -p 256 \
	    -b 4096 \
	    -s "$(PICO_8M_LITTLEFS_SIZE)" \
	    "$(PICO_8M_LITTLEFS_IMAGE)"

$(PICO_8M_MERGED): $(PICO_8M_APP) $(PICO_8M_LITTLEFS_IMAGE)
	@python3 "$(ESPTOOL)" \
	    --chip esp32 \
	    merge_bin \
	    -o "$(PICO_8M_MERGED)" \
	    --flash_mode dio \
	    --flash_freq 40m \
	    --flash_size 8MB \
	    0x1000 "$(PICO_8M_BOOTLOADER)" \
	    0x8000 "$(PICO_8M_PARTITIONS)" \
	    0x10000 "$(PICO_8M_APP)" \
	    "$(PICO_8M_LITTLEFS_OFFSET)" "$(PICO_8M_LITTLEFS_IMAGE)"
	size=$$(stat -c %s "$(PICO_8M_MERGED)")
	test "$$size" -le "$(PICO_8M_FLASH_SIZE)" || { echo "Error: Pico image exceeds 8 MB: $$size bytes" >&2; exit 1; }
	if [ "$$size" -lt "$(PICO_8M_FLASH_SIZE)" ]; then
	    padding=$$(($(PICO_8M_FLASH_SIZE) - size))
	    head -c "$$padding" /dev/zero | tr '\000' '\377' >> "$(PICO_8M_MERGED)"
	fi
	test "$$(stat -c %s "$(PICO_8M_MERGED)")" -eq "$(PICO_8M_FLASH_SIZE)"

clean:
	@rm -rf "$(BUILD_DIR)" "$(DATA_DIR)" "$(MINIFIED_DATA_DIR)"

FORCE:
