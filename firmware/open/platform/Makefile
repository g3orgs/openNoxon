CLANG ?= clang
LLD ?= ld.lld
LLVM_NM ?= llvm-nm
OBJCOPY ?= llvm-objcopy
PYTHON ?= python3
BUILD ?= build
ARM_LIBGCC ?= $(shell arm-none-eabi-gcc -mcpu=arm926ej-s -mfloat-abi=soft -print-libgcc-file-name 2>/dev/null)

ARCH = --target=arm-none-eabi -mcpu=arm926ej-s -marm -mfloat-abi=soft
CFLAGS = -std=c11 -Os -Wall -Wextra -Werror -pedantic -ffreestanding \
	-fno-builtin -fno-unwind-tables -fno-asynchronous-unwind-tables \
	-fno-stack-protector -ffunction-sections -fdata-sections
LDFLAGS = --fatal-warnings --no-undefined --gc-sections --build-id=none
MODES = nor-model sdram-model
OBJECTS = $(BUILD)/entry.o $(BUILD)/probe.o
UI_OBJECTS = $(addprefix $(BUILD)/,entry.o probe-with-ui.o probe-ui.o noxon-ui.o st7565s.o ir-frame.o noxon-lcd-bus.o)
UI_OBJECTS += $(BUILD)/strings.o $(BUILD)/memory.o
SERVICE_OBJECTS = $(addprefix $(BUILD)/,probe-services.o dhcp.o journal.o radio-http.o pcm.o device.o device-check.o noxon-macb.o test-noxon-macb.o)

.PHONY: all test test-ui
all: $(addprefix $(BUILD)/probe-,$(addsuffix .bin,$(MODES)))

$(sort $(OBJECTS) $(UI_OBJECTS) $(SERVICE_OBJECTS)): Makefile

$(BUILD):
	mkdir -p "$@"

$(BUILD)/entry.o: entry.S | $(BUILD)
	$(CLANG) $(ARCH) -c "$<" -o "$@"

$(BUILD)/probe.o: probe.c | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/probe-with-ui.o: probe.c probe_tests.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -DPROBE_TEST_UI -c "$<" -o "$@"

$(BUILD)/probe-ui.o: probe_ui.c probe_tests.h ../ui/noxon_ui.h st7565s.h ir_frame.h noxon_lcd_bus.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -I../ui -c "$<" -o "$@"

$(BUILD)/st7565s.o: st7565s.c st7565s.h font5x8.inc | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/ir-frame.o: ir_frame.c ir_frame.h ../ui/noxon_ui.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -I../ui -c "$<" -o "$@"

# Use the firmware's freestanding ARM memory helpers for the settings snapshot.
$(BUILD)/strings.o: ../standalone/strings.c ../codec/arm_test/string.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -I../codec/arm_test -c "$<" -o "$@"

$(BUILD)/memory.o: ../codec/arm_test/memory.c ../codec/arm_test/string.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/noxon-lcd-bus.o: noxon_lcd_bus.c noxon_lcd_bus.h st7565s.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/noxon-ui.o: ../ui/noxon_ui.c ../ui/noxon_ui.h ../ui/labels.h ../ui/labels.inc ../ui/clock.inc ../ui/alarm.inc ../ui/saver.inc ../ui/version.h ../../uart-smoke/t09_stations.inc | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -I../ui -c "$<" -o "$@"

$(BUILD)/probe-services.o: probe_services.c probe_tests.h ../ui/noxon_ui.h ../network/dhcp.h ../settings/journal.h ../stream/radio_http.h ../audio/pcm.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -I../ui -I../network -I../settings -I../stream -I../audio -c "$<" -o "$@"

$(BUILD)/dhcp.o: ../network/dhcp.c ../network/dhcp.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/device.o: ../app/device.c ../app/device.h ../ui/noxon_ui.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/device-check.o: ../app/device_check.c ../app/device.h ../ui/noxon_ui.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/noxon-macb.o: noxon_macb.c noxon_macb.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/test-noxon-macb.o: test_noxon_macb.c noxon_macb.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/journal.o: ../settings/journal.c ../settings/journal.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/radio-http.o: ../stream/radio_http.c ../stream/radio_http.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/pcm.o: ../audio/pcm.c ../audio/pcm.h | $(BUILD)
	$(CLANG) $(ARCH) $(CFLAGS) -c "$<" -o "$@"

$(BUILD)/probe-nor-model.elf: probe.ld $(OBJECTS)
	$(LLD) $(LDFLAGS) --defsym=probe_image_base=0x40140080 -T "$<" $(OBJECTS) -o "$@"

$(BUILD)/probe-sdram-model.elf: probe.ld $(OBJECTS)
	$(LLD) $(LDFLAGS) --defsym=probe_image_base=0x60008000 -T "$<" $(OBJECTS) -o "$@"

$(BUILD)/probe-ui-model.elf: probe.ld $(UI_OBJECTS) $(SERVICE_OBJECTS) $(ARM_LIBGCC)
	@test -f "$(ARM_LIBGCC)" || { echo 'ARM_LIBGCC benötigt libgcc.a für ARM926 Softfloat.'; exit 1; }
	$(LLD) $(LDFLAGS) --defsym=probe_image_base=0x60008000 -T "$<" $(filter %.o,$^) "$(ARM_LIBGCC)" -o "$@"

$(BUILD)/%.bin: $(BUILD)/%.elf
	$(OBJCOPY) -O binary "$<" "$@"

test: all
	$(PYTHON) -B test_probe.py --nm "$(LLVM_NM)" --build "$(BUILD)"

test-ui: all $(BUILD)/probe-ui-model.bin
	$(PYTHON) -B test_probe.py --nm "$(LLVM_NM)" --build "$(BUILD)" --ui
