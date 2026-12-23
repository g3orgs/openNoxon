CC ?= cc
PYTHON ?= python3
BUILD := build
CFLAGS ?= -O2
WARNINGS := -std=c11 -Wall -Wextra -Wpedantic -Werror

.PHONY: all test test-c test-http test-mqtt test-arm test-codec test-wifi-stream test-wpa2 serve standalone
all: $(BUILD)/noxon_ui.so $(BUILD)/dhcp.so $(BUILD)/journal.so $(BUILD)/radio_http.so

$(BUILD):
	mkdir -p "$@"

LCD_VIEW := platform/lcd_view.c platform/lcd_view.h platform/st7565s.h platform/font5x8.inc platform/logo_t02.inc
$(BUILD)/noxon_ui.so: ui/noxon_ui.c ui/noxon_ui.h ui/clock.inc ui/alarm.inc ui/saver.inc ui/labels.h ui/labels.inc ui/version.h app/mqtt_control.c app/mqtt_control.h app/mqtt_discovery.c app/mqtt_discovery.h web/api.c web/api.h web/service.h web/recovery.c web/http_server.h ../uart-smoke/t09_stations.inc $(LCD_VIEW) | $(BUILD)
	$(CC) $(CFLAGS) $(WARNINGS) -shared -fPIC ui/noxon_ui.c app/mqtt_control.c app/mqtt_discovery.c web/api.c web/recovery.c platform/lcd_view.c -o "$@"

$(BUILD)/dhcp.so: network/dhcp.c network/dhcp.h network/link.c network/link.h | $(BUILD)
	$(CC) $(CFLAGS) $(WARNINGS) -shared -fPIC network/dhcp.c network/link.c -o "$@"

$(BUILD)/journal.so: settings/journal.c settings/journal.h settings/store.c settings/store.h | $(BUILD)
	$(CC) $(CFLAGS) $(WARNINGS) -shared -fPIC settings/journal.c settings/store.c -o "$@"

$(BUILD)/radio_http.so: stream/radio_http.c stream/radio_http.h | $(BUILD)
	$(CC) $(CFLAGS) $(WARNINGS) -shared -fPIC $< -o "$@"

# Workspaces mounted with fixed CIFS permissions cannot execute binaries here.
test-c:
	@set -e; temp_dir=$$(mktemp -d); trap 'rm -rf -- "$$temp_dir"' EXIT; \
	$(CC) $(CFLAGS) $(WARNINGS) ui/test_noxon_ui.c ui/noxon_ui.c -o "$$temp_dir/ui"; \
	"$$temp_dir/ui"; \
	$(CC) $(CFLAGS) $(WARNINGS) platform/test_lcd_view.c platform/lcd_view.c ui/noxon_ui.c -o "$$temp_dir/lcd"; \
	"$$temp_dir/lcd"; \
	$(CC) $(CFLAGS) $(WARNINGS) network/test_wlan_scan.c network/wlan_scan.c -o "$$temp_dir/wlan"; \
	"$$temp_dir/wlan"; \
	$(CC) $(CFLAGS) $(WARNINGS) platform/test_bcm4318_d11.c platform/bcm4318_d11.c -o "$$temp_dir/d11"; \
	"$$temp_dir/d11"; \
	$(CC) $(CFLAGS) $(WARNINGS) platform/test_bcm4318_pio.c platform/bcm4318_d11.c platform/bcm4318_pio.c network/wlan_scan.c -o "$$temp_dir/pio"; \
	"$$temp_dir/pio"; \
	$(CC) $(CFLAGS) $(WARNINGS) platform/test_bcm4318_tx.c platform/bcm4318_pio.c platform/bcm4318_d11.c -o "$$temp_dir/wlan_tx"; \
	"$$temp_dir/wlan_tx"; \
	$(CC) $(CFLAGS) $(WARNINGS) platform/test_bcm4318_gphy.c platform/bcm4318_gphy.c -o "$$temp_dir/gphy"; \
	"$$temp_dir/gphy"; \
	$(CC) $(CFLAGS) $(WARNINGS) platform/test_bcm4318_sprom.c platform/bcm4318_pccard.c -o "$$temp_dir/sprom"; \
	"$$temp_dir/sprom"; \
	$(CC) $(CFLAGS) $(WARNINGS) app/device.c app/device_check.c app/test_device.c ui/noxon_ui.c -o "$$temp_dir/app"; \
	"$$temp_dir/app"; \
	$(CC) $(CFLAGS) $(WARNINGS) settings/test_store.c settings/store.c -o "$$temp_dir/settings"; \
	"$$temp_dir/settings"; \
	$(CC) $(CFLAGS) $(WARNINGS) settings/test_nor.c settings/nor.c settings/store.c -o "$$temp_dir/nor"; \
	"$$temp_dir/nor"; \
	$(CC) $(CFLAGS) $(WARNINGS) stream/test_radio_http.c stream/radio_http.c -o "$$temp_dir/stream"; \
	"$$temp_dir/stream"; \
	$(CC) $(CFLAGS) $(WARNINGS) stream/test_radio_m3u.c stream/radio_m3u.c -o "$$temp_dir/m3u"; \
	"$$temp_dir/m3u"; \
	$(CC) $(CFLAGS) $(WARNINGS) standalone/test_mp3_buffer.c -o "$$temp_dir/mp3-buffer"; \
	"$$temp_dir/mp3-buffer"; \
	$(CC) $(CFLAGS) $(WARNINGS) network/test_link.c network/link.c -o "$$temp_dir/link"; \
	"$$temp_dir/link"; \
	$(CC) $(CFLAGS) $(WARNINGS) -DNX_MACB_STANDALONE_TEST platform/test_noxon_macb.c platform/noxon_macb.c -o "$$temp_dir/mac"; \
	"$$temp_dir/mac"; \
	$(CC) $(CFLAGS) $(WARNINGS) audio/test_pcm.c audio/pcm.c -lm -o "$$temp_dir/pcm"; \
	"$$temp_dir/pcm"

test: all test-c
	$(PYTHON) -m unittest -v sim.test_radio sim.test_web_api sim.test_clock sim.test_alarms sim.test_saver sim.test_stations update.test_recovery update.test_package

test-http: all
	$(PYTHON) -m unittest -v sim.test_http

test-mqtt: all
	$(PYTHON) -m unittest -v sim.test_mqtt

test-arm:
	$(MAKE) -C platform test test-ui

test-codec:
	$(PYTHON) -m codec.test_mp3 --cc "$(CC)"
	@set -e; temp_dir=$$(mktemp -d); trap 'rm -rf -- "$$temp_dir"' EXIT; \
	$(CC) $(CFLAGS) $(WARNINGS) codec/test_noxon_ogg.c codec/noxon_ogg.c -o "$$temp_dir/ogg"; \
	"$$temp_dir/ogg"
	$(PYTHON) -m audio.test_pipeline "$(CC)" "$(FAAD_HOST_DIR)" "$(OPUS_HOST_DIR)"

test-wifi-stream:
	$(PYTHON) -m standalone.test_wifi_stream "$(CC)" "$(FAAD_HOST_DIR)" "$(OPUS_HOST_DIR)"

# Offline. This target needs BearSSL built for the host, see network/WPA2.md.
WPA2_SRC := network/wlan_wpa2.c network/wlan_crypto.c
test-wpa2:
	@test -f "$(BEARSSL_HOST_DIR)/libbearssl.a" || { echo "Set BEARSSL_HOST_DIR (see network/WPA2.md)"; exit 1; }
	@set -e; temp_dir=$$(mktemp -d); trap 'rm -rf -- "$$temp_dir"' EXIT; \
	$(CC) $(CFLAGS) $(WARNINGS) -I"$(BEARSSL_HOST_DIR)/inc" -DNX_WPA2_TEST_DHCP \
		network/test_wlan_wpa2.c $(WPA2_SRC) network/link.c network/dhcp.c \
		"$(BEARSSL_HOST_DIR)/libbearssl.a" -o "$$temp_dir/wpa"; \
	"$$temp_dir/wpa"; \
	$(CC) $(CFLAGS) $(WARNINGS) -I"$(BEARSSL_HOST_DIR)/inc" standalone/test_wlan_link.c \
		standalone/wlan_link.c $(WPA2_SRC) "$(BEARSSL_HOST_DIR)/libbearssl.a" -o "$$temp_dir/link"; \
	"$$temp_dir/link"; \
	$(CC) $(CFLAGS) $(WARNINGS) -I"$(BEARSSL_HOST_DIR)/inc" -ffunction-sections -fdata-sections \
		-Wl,--gc-sections standalone/test_wifi_retry.c $(WPA2_SRC) ui/noxon_ui.c app/device.c \
		web/api.c "$(BEARSSL_HOST_DIR)/libbearssl.a" -o "$$temp_dir/retry"; \
	"$$temp_dir/retry"

serve: all
	$(PYTHON) -m sim.server

standalone:
	$(MAKE) -C standalone all
