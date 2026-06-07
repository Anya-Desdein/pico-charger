ESC := $(shell printf '\e')
RED := $(ESC)[0;31m
GREEN := $(ESC)[0;32m
PURPLE := $(ESC)[0;35m
ZERO := $(ESC)[0;0m

CONFIG_HOSTNAME   := "pico_furnace"
CONFIG_FURNACE_FIRE_PIN := 21

TMP_CONFIG_FILE = /tmp/pico_furnace_config

ifneq ($(wildcard .config),)
include .config
else
ifeq (,$(filter clean distclean,$(MAKECMDGOALS)))
$(error Create .config file or use one from configs/)
endif
endif

CFLAGS += -DCONFIG_HOSTNAME=${CONFIG_HOSTNAME}
CFLAGS += -DCONFIG_FURNACE_FIRE_PIN=${CONFIG_FURNACE_FIRE_PIN}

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
	CFLAGS="$(CFLAGS)" \
	CONFIG_HOSTNAME=$(CONFIG_HOSTNAME) \
	CONFIG_FLASH=$(CONFIG_FLASH) \
	./configure_wifi.sh

ninja: build/
	ninja -C build/

build/furnace.uf2: ninja
flash: build/furnace.uf2
	scripts/rpiflash.sh $(RPI_USB)

clean:
	rm -rf build/
	rm -f .cflags .cflags.prev

distclean: clean
	rm -f .config

check_cflags:
	@ if [ -e .cflags.prev ] && ! cmp -s .cflags .cflags.prev; then \
		echo "Error: CFLAGS changed"; \
		exit 1; \
	fi

	@ if [ -e .cflags ]; then \
		mv -f .cflags .cflags.prev; \
	fi

	@ echo "$(CFLAGS)" > .cflags

.PHONY: ninja flash clean distclean pico_sdk print_config check_cflags
