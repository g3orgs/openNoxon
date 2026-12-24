CC ?= cc
CLANG ?= clang-21
LLD ?= ld.lld-21
OBJCOPY ?= llvm-objcopy-21
NM ?= llvm-nm-21
PYTHON ?= python3
BUILD ?= build
LWIP_SRC ?= ../network/tcp/build/lwip
ARM_LIBGCC ?= $(shell arm-none-eabi-gcc -mcpu=arm926ej-s -mfloat-abi=soft -print-libgcc-file-name 2>/dev/null)
ARM_C_HEADERS ?=
BCD_STOCK ?= ../../original/TerraTec_NOXON_90elf_Firmware_6921.zip
RELEASE_VERSION ?= v0.1.0
BCD_TIMESTAMP ?= 2026-12-22T17:45:00

ifneq ($(filter release,$(MAKECMDGOALS)),)
BOARD_ETHERNET = 1
BOARD_LCD_SELECT = 3
BOARD_LCD_GRAPHICS = 1
BOARD_LCD_FINE = 1
BOARD_AUDIO = 1
BOARD_KEYS = 1
BOARD_WEB = 1
BOARD_WEB_VERSION = openNoxon-v0.1.0
BOARD_MQTT = 1
BOARD_SETTINGS = 1
BOARD_WPA2 = 1
BOARD_TLS = 1
BOARD_WLAN_DIAG = 1
BOARD_WLAN_CHANNEL ?= 1
endif

BOARD_MAC ?=
BOARD_ETHERNET ?= 0
BOARD_LCD_SELECT ?=
BOARD_LCD_GRAPHICS ?= 0
BOARD_LCD_FINE ?= 0
BOARD_AUDIO ?= 0
BOARD_KEYS ?= 0
BOARD_IR_DIAG ?= 0
BOARD_WEB ?= 0
BOARD_WEB_VERSION ?= openNoxon
BOARD_MQTT ?= 0
BOARD_SETTINGS ?= 0
BOARD_WPA2 ?= 0
BOARD_TLS ?= 0
BOARD_WLAN_DIAG ?= 0
EXPERIMENTAL_LIVE_SCAN ?= 0
BOARD_WLAN_CHANNEL ?= 0
BOARD_WLAN_FW_DIR ?=
BOARD_SDRAM_INIT ?= 1
LIBMAD_DIR ?=
FAAD_DIR ?=
OPUS_DIR ?=
BEARSSL_DIR ?=
HOST_BEARSSL_DIR ?=

ARCH := --target=arm-none-eabi -mcpu=arm926ej-s -marm -mfloat-abi=soft
WARN := -std=c11 -Wall -Wextra -Wpedantic -Werror
ARM_FLAGS := $(ARCH) $(WARN) -Os -ffreestanding -fno-builtin -fno-stack-protector \
	-fno-unwind-tables -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections
LWIP_INCLUDE := -I../network/tcp -I"$(LWIP_SRC)/src/include"
ARM_INCLUDE := $(LWIP_INCLUDE) -DLWIP_NO_CTYPE_H=1 $(if $(ARM_C_HEADERS),-isystem "$(ARM_C_HEADERS)")
CORE := def dns inet_chksum init ip mem memp netif pbuf stats tcp tcp_in tcp_out timeouts udp
IP4 := etharp icmp ip4 ip4_addr
LWIP_UNITS := $(addprefix core/,$(CORE)) $(addprefix core/ipv4/,$(IP4)) netif/ethernet
LWIP_OBJS := $(addprefix $(BUILD)/lwip/,$(addsuffix .o,$(LWIP_UNITS)))
LWIP_FILES := $(addprefix $(LWIP_SRC)/src/,$(addsuffix .c,$(LWIP_UNITS)))

NETWORK := network/standalone_net.c network/link.c network/dhcp.c network/tcp/port.c \
	stream/radio_http.c stream/radio_m3u.c
RADIO := standalone/radio.c app/device.c ui/noxon_ui.c platform/st7565s.c \
	audio/standalone_audio.c audio/pipeline.c audio/pcm.c audio/resample.c codec/noxon_mp3.c
BOARD := standalone/board.c standalone/board_eth.c platform/noxon_macb.c platform/macb_runtime.c
ARM_SRC := $(NETWORK) $(RADIO) $(BOARD) standalone/strings.c codec/arm_test/memory.c
ARM_OBJS := $(addprefix $(BUILD)/,$(ARM_SRC:.c=.o)) $(BUILD)/start.o $(LWIP_OBJS)

ifneq ($(BOARD_MAC),)
ARM_INCLUDE += -DNX_BOARD_ETH_MAC=0x$(BOARD_MAC)ULL
endif
ifneq ($(strip $(filter 1,$(BOARD_ETHERNET))$(BOARD_MAC)),)
ARM_INCLUDE += -DNX_BOARD_ETHERNET
ARM_OBJS += $(BUILD)/standalone/eth_clock.o $(BUILD)/standalone/reboot.o
endif
ifneq ($(BOARD_LCD_SELECT),)
ARM_INCLUDE += -DNX_BOARD_LCD_SELECT=$(BOARD_LCD_SELECT)
ARM_OBJS += $(BUILD)/standalone/board_lcd.o $(BUILD)/platform/noxon_lcd_bus.o
ifeq ($(BOARD_LCD_FINE),1)
ARM_INCLUDE += -DNX_BOARD_LCD_FINE
endif
ifeq ($(BOARD_LCD_GRAPHICS),1)
ARM_INCLUDE += -DNX_BOARD_LCD_GRAPHICS
ARM_OBJS += $(BUILD)/platform/lcd_view.o
endif
endif
ifeq ($(BOARD_KEYS),1)
ARM_INCLUDE += -DNX_BOARD_KEYS
ARM_OBJS += $(BUILD)/standalone/board_keys.o $(BUILD)/platform/ir_frame.o
endif
ifeq ($(BOARD_IR_DIAG),1)
ifneq ($(BOARD_KEYS)$(BOARD_AUDIO),11)
$(error BOARD_IR_DIAG requires BOARD_KEYS=1 and BOARD_AUDIO=1)
endif
ARM_INCLUDE += -DNX_BOARD_IR_DIAG
endif
ifeq ($(BOARD_WEB),1)
ARM_INCLUDE += -DNX_BOARD_WEB
ARM_OBJS += $(BUILD)/standalone/web_page.o $(BUILD)/web/api.o $(BUILD)/web/http_server.o $(BUILD)/web/recovery.o
endif
$(BUILD)/ui/noxon_ui.o $(BUILD)/web/api.o: private ARM_INCLUDE += \
	-DNX_FIRMWARE_VERSION='"$(BOARD_WEB_VERSION)"' -DNX_FIRMWARE_BUILD='"$(BCD_TIMESTAMP)"'
ifeq ($(BOARD_SETTINGS),1)
ARM_INCLUDE += -DNX_BOARD_SETTINGS
ARM_OBJS += $(BUILD)/standalone/board_settings.o $(BUILD)/settings/nor.o $(BUILD)/settings/store.o
endif
ifeq ($(BOARD_MQTT),1)
ifneq ($(BOARD_WEB)$(BOARD_SETTINGS),11)
$(error BOARD_MQTT requires BOARD_WEB=1 and BOARD_SETTINGS=1)
endif
ARM_INCLUDE += -DNX_BOARD_MQTT
ARM_OBJS += $(BUILD)/network/mqtt_client.o $(BUILD)/network/tcp/mqtt_lwip.o $(BUILD)/app/mqtt_control.o $(BUILD)/app/mqtt_discovery.o
$(BUILD)/network/tcp/mqtt_lwip.o: private ARM_INCLUDE += -I"$(LWIP_SRC)/src/apps/mqtt"
endif
ifeq ($(BOARD_WLAN_DIAG),1)
ARM_INCLUDE += -DNX_BOARD_WLAN_DIAG
ifeq ($(EXPERIMENTAL_LIVE_SCAN),1)
ARM_INCLUDE += -DNX_EXPERIMENTAL_LIVE_SCAN
endif
ARM_OBJS += $(BUILD)/standalone/board_wlan.o $(BUILD)/platform/bcm4318_pccard.o
ifneq ($(BOARD_WLAN_FW_DIR),)
ARM_INCLUDE += -DNX_BOARD_WLAN_FW_DIAG
ARM_OBJS += $(BUILD)/standalone/wlan_fw.o $(BUILD)/platform/bcm4318_d11.o \
	$(BUILD)/platform/bcm4318_pio.o $(BUILD)/platform/bcm4318_gphy.o $(BUILD)/network/wlan_scan.o
WLAN_UCODE := $(BOARD_WLAN_FW_DIR)/ucode5.fw
WLAN_BASE := $(BOARD_WLAN_FW_DIR)/b0g0initvals5.fw
WLAN_BAND := $(BOARD_WLAN_FW_DIR)/b0g0bsinitvals5.fw
endif
endif
ifeq ($(BOARD_WPA2),1)
ifneq ($(BOARD_WLAN_DIAG),1)
$(error BOARD_WPA2 requires BOARD_WLAN_DIAG=1)
endif
ifeq ($(strip $(BOARD_WLAN_FW_DIR)),)
$(error BOARD_WPA2 requires BOARD_WLAN_FW_DIR)
endif
ifeq ($(strip $(BEARSSL_DIR)),)
$(error BOARD_WPA2 requires BEARSSL_DIR)
endif
ifneq ($(filter $(BOARD_WLAN_CHANNEL),0 1 2 3 4 5 6 7 8 9 10 11 12 13),$(BOARD_WLAN_CHANNEL))
$(error BOARD_WLAN_CHANNEL must be 0 (automatic) or 1 to 13)
endif
ARM_INCLUDE += -DNX_BOARD_WPA2 -DNX_BOARD_WLAN_CHANNEL=$(BOARD_WLAN_CHANNEL) -I"$(BEARSSL_DIR)/inc"
ARM_OBJS += $(BUILD)/standalone/wlan_link.o $(BUILD)/network/wlan_wpa2.o $(BUILD)/network/wlan_crypto.o
BEARSSL := $(BEARSSL_DIR)/libbearssl.a
endif
ifeq ($(BOARD_TLS),1)
ifneq ($(BOARD_WPA2),1)
$(error BOARD_TLS requires BOARD_WPA2=1 for the NOXON hardware RNG)
endif
# Use the previous UTC day so a build performed in any time zone can start.
TLS_MIN_UTC := $(shell $(PYTHON) -c 'from datetime import datetime, timezone; import sys; print(int(datetime.fromisoformat(sys.argv[1][:10]).replace(tzinfo=timezone.utc).timestamp()) - 86400)' "$(BCD_TIMESTAMP)")
ARM_INCLUDE += -DNX_BOARD_TLS -DNX_TLS_MIN_UTC=$(TLS_MIN_UTC)u
ARM_OBJS += $(BUILD)/network/stream_tls.o
endif
ifeq ($(BOARD_AUDIO),1)
ARM_INCLUDE += -DNX_BOARD_AUDIO
ARM_OBJS += $(BUILD)/standalone/board_audio.o $(BUILD)/standalone/av_port.o \
	$(BUILD)/standalone/av_test.o $(BUILD)/standalone/av_gpio_test.o $(BUILD)/standalone/av_pll.o \
	$(BUILD)/standalone/av_counter.o $(BUILD)/standalone/av_dma.o $(BUILD)/standalone/cache.o
endif
ifeq ($(BOARD_SDRAM_INIT),1)
ARM_INCLUDE += -DNX_BOARD_SDRAM_INIT
ARM_OBJS += $(BUILD)/sdram.o $(BUILD)/standalone/training.o
endif
ifneq ($(LIBMAD_DIR),)
ARM_INCLUDE += -DNOXON_MP3_LIBMAD -I"$(LIBMAD_DIR)"
LIBMAD := $(LIBMAD_DIR)/libmad.a
endif
ifneq ($(FAAD_DIR),)
ARM_INCLUDE += -DNOXON_AAC -I"$(FAAD_DIR)"
ARM_OBJS += $(BUILD)/codec/noxon_aac.o
FAAD := $(FAAD_DIR)/libfaad.a
endif
ifneq ($(OPUS_DIR),)
ARM_INCLUDE += -DNOXON_OPUS -I"$(OPUS_DIR)"
ARM_OBJS += $(BUILD)/codec/noxon_opus.o $(BUILD)/codec/noxon_ogg.o
OPUS := $(OPUS_DIR)/libopus.a
endif

.PHONY: all check package release test test-tls test-boot test-sdram test-lcd test-ethernet test-cache test-keys test-av test-reboot test-wlan-probe test-wlan-start test-wlan-passive test-wlan-station test-web test-mqtt FORCE
all: check $(BUILD)/openNoxon.bin

check:
	@test -f "$(LWIP_SRC)/src/core/init.c" || { echo 'LWIP_SRC benötigt die Quellen aus network/tcp/fetch_lwip.py.'; exit 1; }
	@test -f "$(ARM_LIBGCC)" || { echo 'ARM_LIBGCC benötigt libgcc.a für ARM926 Softfloat.'; exit 1; }
ifneq ($(FAAD_DIR),)
	@test -f "$(FAAD)" || { echo 'FAAD_DIR benötigt den ARM-Festkommabuild aus codec/build_faad.py.'; exit 1; }
endif
ifneq ($(OPUS_DIR),)
	@test -f "$(OPUS)" || { echo 'OPUS_DIR benötigt den ARM-Festkommabuild aus codec/build_opus.py.'; exit 1; }
endif
ifneq ($(filter release,$(MAKECMDGOALS)),)
	@test -n "$(LIBMAD)" && test -f "$(LIBMAD)" || { echo 'LIBMAD_DIR benötigt den ARM-Festkommabuild aus codec/build_libmad.py.'; exit 1; }
	@test -f "$(BCD_STOCK)" || { echo 'BCD_STOCK benötigt das TerraTec-Paket 6921 für den NOXON 90elf.'; exit 1; }
endif

$(BUILD)/flags: FORCE
	@mkdir -p "$(@D)"
	@printf '%s\n' '$(CLANG) $(ARM_FLAGS) $(ARM_INCLUDE) $(LLD) $(ARM_LIBGCC) $(LIBMAD) $(FAAD) $(OPUS) $(BEARSSL) $(BOARD_WEB_VERSION) $(BCD_TIMESTAMP)' > "$@.tmp"
	@if ! cmp -s "$@.tmp" "$@"; then mv "$@.tmp" "$@"; else rm "$@.tmp"; fi

$(BUILD)/%.o: ../%.c $(BUILD)/flags Makefile
	@mkdir -p "$(@D)"
	$(CLANG) $(ARM_FLAGS) $(ARM_INCLUDE) -MMD -MP -c "$<" -o "$@"

$(BUILD)/lwip/%.o: $(LWIP_SRC)/src/%.c $(BUILD)/flags Makefile
	@mkdir -p "$(@D)"
	$(CLANG) $(ARM_FLAGS) $(ARM_INCLUDE) -MMD -MP -c "$<" -o "$@"

$(BUILD)/start.o: start.S $(BUILD)/flags Makefile
	$(CLANG) $(ARCH) $(ARM_INCLUDE) -c "$<" -o "$@"

$(BUILD)/sdram.o: sdram.S $(BUILD)/flags Makefile
	$(CLANG) $(ARCH) -c "$<" -o "$@"

$(BUILD)/standalone/wlan_fw.o: wlan_fw.S $(WLAN_UCODE) $(WLAN_BASE) $(WLAN_BAND) $(BUILD)/flags Makefile
	@mkdir -p "$(@D)"
	$(CLANG) $(ARCH) -DNX_WLAN_UCODE='"$(WLAN_UCODE)"' -DNX_WLAN_BASE='"$(WLAN_BASE)"' \
		-DNX_WLAN_BAND='"$(WLAN_BAND)"' -c "$<" -o "$@"

$(BUILD)/standalone/web_page.o: web_page.S ../web/ui/device.html $(BUILD)/flags Makefile
	@mkdir -p "$(@D)"
	@sed 's/{{LOCAL_TOKEN}}//' ../web/ui/device.html > "$(BUILD)/standalone/device.html"
	$(CLANG) $(ARCH) -DNX_WEB_PAGE='"$(BUILD)/standalone/device.html"' -c "$<" -o "$@"

$(BUILD)/openNoxon.elf: standalone.ld $(ARM_OBJS) $(LIBMAD) $(FAAD) $(OPUS) $(BEARSSL)
	$(LLD) --fatal-warnings --no-undefined --gc-sections --build-id=none -T "$<" \
		$(ARM_OBJS) $(LIBMAD) $(FAAD) $(OPUS) $(BEARSSL) "$(ARM_LIBGCC)" -Map="$(BUILD)/openNoxon.map" -o "$@"

$(BUILD)/openNoxon.bin: $(BUILD)/openNoxon.elf
	$(OBJCOPY) -O binary "$<" "$@"

package: all
	$(PYTHON) -B pack.py "$(BUILD)/openNoxon.bin" "$(BUILD)/openNoxon-standalone-lab.bcd" --stock "$(BCD_STOCK)" --timestamp "$(BCD_TIMESTAMP)"

release: all
	$(PYTHON) -B pack.py "$(BUILD)/openNoxon.bin" "$(BUILD)/openNoxon-90elf-v1.4-$(RELEASE_VERSION).bcd" --stock "$(BCD_STOCK)" --timestamp "$(BCD_TIMESTAMP)"

test-boot: all
	$(PYTHON) -B test_boot.py "$(BUILD)" --nm "$(NM)"

test-sdram: all
	$(PYTHON) -B test_sdram.py "$(BUILD)" --nm "$(NM)"
	$(PYTHON) -B test_training.py "$(BUILD)" --nm "$(NM)"

test-lcd: all
	$(PYTHON) -B test_lcd.py "$(BUILD)" --nm "$(NM)"
ifeq ($(BOARD_LCD_FINE),1)
	$(PYTHON) -B test_lcd_fine.py "$(BUILD)" --nm "$(NM)"
endif

test-wlan-probe: all
	$(PYTHON) -B test_wlan_probe.py "$(BUILD)" --nm "$(NM)"

test-wlan-start: all
	$(PYTHON) -B test_bcm4318_start.py "$(BUILD)" --nm "$(NM)"

test-wlan-passive: all
	$(PYTHON) -B test_wlan_passive.py "$(BUILD)" --nm "$(NM)"

test-wlan-station: all
	$(PYTHON) -B test_wlan_station.py "$(BUILD)" --nm "$(NM)" $(if $(filter 1,$(EXPERIMENTAL_LIVE_SCAN)),--live-scan)

ifeq ($(BOARD_WEB),1)
test-web: all
endif
test-web:
ifeq ($(BOARD_WEB),1)
	$(PYTHON) -B test_web_device.py "$(BUILD)" --nm "$(NM)"
endif
	@set -eu; build=$$(mktemp -d); trap 'rm -rf -- "$$build"' EXIT; \
	$(CC) $(WARN) -O2 -fsanitize=undefined $(LWIP_INCLUDE) \
		../web/test_http_server.c ../web/http_server.c ../web/recovery.c ../network/tcp/port.c \
		$(LWIP_FILES) -o "$$build/web"; \
	"$$build/web"

test-mqtt:
	@set -eu; build=$$(mktemp -d); trap 'rm -rf -- "$$build"' EXIT; \
	$(CC) $(WARN) -O2 -fsanitize=undefined $(LWIP_INCLUDE) -I"$(LWIP_SRC)/src/apps/mqtt" \
		../network/test_mqtt_client.c ../network/mqtt_client.c ../network/tcp/mqtt_lwip.c ../app/mqtt_discovery.c \
		../network/tcp/port.c $(LWIP_FILES) -o "$$build/mqtt"; \
	"$$build/mqtt"

test-tls:
	@test -f "$(HOST_BEARSSL_DIR)/libbearssl.a" || { echo 'HOST_BEARSSL_DIR benötigt den Host-Build aus network/build_bearssl.py.'; exit 1; }
	@set -eu; build=$$(mktemp -d); trap 'rm -rf -- "$$build"' EXIT; \
	$(CC) $(WARN) -O2 -fsanitize=undefined $(LWIP_INCLUDE) -DNX_BOARD_TLS -I"$(HOST_BEARSSL_DIR)/inc" \
		$(addprefix ../,$(NETWORK)) $(LWIP_FILES) ../network/test_lan_peer.c \
		../network/test_standalone_net.c ../network/stream_tls.c ../ui/noxon_ui.c \
		"$(HOST_BEARSSL_DIR)/libbearssl.a" -o "$$build/network"; \
	"$$build/network"

test-ethernet: all
	$(PYTHON) -B test_ethernet.py "$(BUILD)" --nm "$(NM)"

test-cache: all
	$(PYTHON) -B test_cache.py "$(BUILD)" --nm "$(NM)"

test-keys: all
	$(PYTHON) -B test_keys.py "$(BUILD)" --nm "$(NM)"

test-reboot: all
	$(PYTHON) -B test_reboot.py "$(BUILD)" --nm "$(NM)"

test-av: all
	$(PYTHON) -B test_av_port.py "$(BUILD)" --nm "$(NM)"
	$(PYTHON) -B test_av_dma.py "$(BUILD)" --nm "$(NM)"
	$(PYTHON) -B test_av_gpio.py "$(BUILD)" --nm "$(NM)"

test:
	@set -eu; build=$$(mktemp -d); trap 'rm -rf -- "$$build"' EXIT; \
	$(CC) $(WARN) -O2 -fsanitize=undefined -DNX_BOARD_LCD_GRAPHICS $(LWIP_INCLUDE) \
		$(addprefix ../,$(NETWORK) $(RADIO)) $(LWIP_FILES) ../network/test_lan_peer.c \
		../platform/lcd_view.c test_radio.c -o "$$build/radio"; \
	"$$build/radio" ../../uart-smoke/t06_tone.mp3; \
	$(CC) $(WARN) -O2 -fsanitize=undefined $(LWIP_INCLUDE) \
		$(addprefix ../,$(NETWORK)) $(LWIP_FILES) ../network/test_lan_peer.c \
		../network/test_standalone_net.c -o "$$build/network"; \
	"$$build/network"; \
	$(CC) $(WARN) -O2 -fsanitize=undefined ../platform/noxon_macb.c \
		../platform/macb_runtime.c ../platform/test_macb_runtime.c -o "$$build/macb"; \
	"$$build/macb"; \
	$(CC) $(WARN) -O2 -fsanitize=undefined -DNX_BOARD_AUDIO \
		board_audio.c test_board_audio.c -o "$$build/av"; \
	"$$build/av"; \
	$(CC) $(WARN) -O2 -fsanitize=undefined -DNX_BOARD_AUDIO \
		av_test.c test_av_test.c -o "$$build/diagnostics"; \
	"$$build/diagnostics"

-include $(ARM_OBJS:.o=.d)
