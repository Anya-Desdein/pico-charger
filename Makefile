ESC := $(shell printf '\e')
RED := $(ESC)[0;31m
GREEN := $(ESC)[0;32m
PURPLE := $(ESC)[0;35m
ZERO := $(ESC)[0;0m

CONFIG_HOSTNAME := "pico_charger"
CONFIG_FURNACE_FIRE_PIN := 21
CONFIG_BACKEND_ADDR := "192.168.100.25"
CONFIG_BACKEND_PORT := 5000
CONFIG_BACKEND_POLLER := 1

TMP_CONFIG_FILE = /tmp/pico_charger_config

ifneq ($(wildcard .config),)
include .config
else
ifeq (,$(filter clean distclean,$(MAKECMDGOALS)))
$(error Create .config file or use one from configs/)
endif
endif

CONFIG_STAMP = \
	CONFIG_HOSTNAME=$(CONFIG_HOSTNAME) \
	CONFIG_FURNACE_FIRE_PIN=$(CONFIG_FURNACE_FIRE_PIN) \
	CONFIG_BACKEND_ADDR=$(CONFIG_BACKEND_ADDR) \
	CONFIG_BACKEND_PORT=$(CONFIG_BACKEND_PORT) \
	CONFIG_BACKEND_POLLER=$(CONFIG_BACKEND_POLLER)

all: print_config build/ ninja

print_config:
	$(foreach var,$(.VARIABLES),$(if $(filter CONFIG_%,$(var)),\
		$(info $(var)=$($(var)))))

wlan.ini:
	@ echo -ne "$(RED)Error: $(PURPLE)wlan.ini$(RED) file not found! "
	@ echo -e "$(ZERO)Check $(GREEN)README.md$(ZERO) for instructions."
	@ exit 1

checkenv_%:
	@ if [ "${${*}}" = "" ]; then \
		echo -ne "$(RED)Error: Environment variable $(PURPLE)$*$(ZERO) not set. "; \
		echo -e "$(ZERO)Check $(GREEN)README.md$(ZERO) for instructions."; \
		exit 1; \
	fi

pico_sdk: checkenv_PICO_SDK_PATH checkenv_PICO_EXTRAS_PATH

build/: ./configure_wifi.sh wlan.ini pico_sdk check_cflags
	CONFIG_HOSTNAME=$(CONFIG_HOSTNAME) \
	CONFIG_FURNACE_FIRE_PIN=$(CONFIG_FURNACE_FIRE_PIN) \
	CONFIG_BACKEND_ADDR=$(CONFIG_BACKEND_ADDR) \
	CONFIG_BACKEND_PORT=$(CONFIG_BACKEND_PORT) \
	CONFIG_BACKEND_POLLER=$(CONFIG_BACKEND_POLLER) \
	CONFIG_FLASH=$(CONFIG_FLASH) \
	./configure_wifi.sh

ninja: build/
	ninja -C build/

build/furnace.uf2: ninja
flash: build/furnace.uf2
	scripts/rpiflash.sh $(RPI_USB)

clean:
	@if [ -d build ]; then \
		chmod -R u+w build 2>/dev/null || true; \
		rm -rf build/; \
	fi
	rm -f .cflags .cflags.prev

distclean: clean
	rm -f .config

check_cflags:
	@ if [ -e .cflags.prev ] && ! cmp -s .cflags .cflags.prev; then \
		echo "Error: config changed, run make clean"; \
		exit 1; \
	fi

	@ if [ -e .cflags ]; then \
		mv -f .cflags .cflags.prev; \
	fi

	@ echo "$(CONFIG_STAMP)" > .cflags

.PHONY: ninja flash clean distclean pico_sdk print_config check_cflags
