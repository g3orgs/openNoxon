CC ?= cc
CFLAGS ?= -O2
PYTHON ?= python3
BUILD ?= build
LWIP_SRC ?= $(BUILD)/lwip
WARNINGS = -std=c11 -Wall -Wextra -Wpedantic -Werror
ARM_CC ?= clang-21
ARM_LD ?= ld.lld-21
LLVM_SIZE ?= llvm-size-21
LLVM_NM ?= llvm-nm-21

CORE = def dns inet_chksum init ip mem memp netif pbuf stats tcp tcp_in tcp_out timeouts udp
IPV4 = etharp icmp ip4 ip4_addr
UPSTREAM = $(foreach unit,$(CORE),"$(LWIP_SRC)/src/core/$(unit).c")
UPSTREAM += $(foreach unit,$(IPV4),"$(LWIP_SRC)/src/core/ipv4/$(unit).c")
UPSTREAM += "$(LWIP_SRC)/src/netif/ethernet.c"
ARM_UNITS = port $(CORE) $(IPV4) ethernet
ARM_OBJECTS = $(foreach unit,$(ARM_UNITS),"$(BUILD)/arm/$(unit).o")
ARM_CFLAGS = --target=arm-none-eabi -mcpu=arm926ej-s -marm -Os -ffreestanding -fno-builtin

.PHONY: test fetch arm-check check-source
test: check-source
	@set -eu; temporary=$$(mktemp -d); \
	trap 'rm -f -- "$$temporary/test_tcp"; rmdir -- "$$temporary"' EXIT; \
	$(CC) $(CFLAGS) $(WARNINGS) -I. -I../../stream -I"$(LWIP_SRC)/src/include" $(UPSTREAM) \
		port.c test_tcp.c ../../stream/radio_http.c -o "$$temporary/test_tcp"; \
	"$$temporary/test_tcp"

check-source:
	@test -f "$(LWIP_SRC)/src/core/init.c" || { echo 'lwIP-Quellen fehlen. make fetch oder make test LWIP_SRC=Pfad verwenden.' >&2; exit 1; }

fetch:
	$(PYTHON) fetch_lwip.py --destination "$(LWIP_SRC)" $(if $(ARCHIVE),--archive "$(ARCHIVE)")

arm-check: check-source
	@test -f "$(ARM_C_HEADERS)/inttypes.h" || { echo 'ARM_C_HEADERS muss auf die Newlib-Header zeigen.' >&2; exit 1; }
	mkdir -p "$(BUILD)/arm"
	@set -eu; for source in port.c $(UPSTREAM); do \
		file=$${source##*/}; unit=$${file%.c}; \
		$(ARM_CC) $(ARM_CFLAGS) $(WARNINGS) -I. -I"$(LWIP_SRC)/src/include" -isystem "$(ARM_C_HEADERS)" \
			-c "$$source" -o "$(BUILD)/arm/$$unit.o"; \
	done
	$(ARM_LD) -r $(ARM_OBJECTS) -o "$(BUILD)/noxon-lwip-arm.o"
	$(LLVM_SIZE) "$(BUILD)/noxon-lwip-arm.o"
	$(LLVM_NM) -u "$(BUILD)/noxon-lwip-arm.o"
