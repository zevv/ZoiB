# Build from src/. Binaries go in ../out/; package guides in ../doc/packages/.
.DEFAULT_GOAL := all
.DELETE_ON_ERROR:
.PHONY: all clean help FORCE check-dirs
all: pedal linux

# Show one line per build step, the commands with verbose=1, or neither with -s.
ifneq ($(verbose),1)
.SILENT:
quiet := >/dev/null
ifeq ($(findstring s,$(firstword -$(MAKEFLAGS))),)
step = printf '  %-8s %s\n' '$(1)' '$(or $(2),$@)';
endif
endif

# One stock firmware per build: image layout, symbol ABI and host catalogue.
export FW_VERSION := 0541
FW_DIR := firmware/fw/$(FW_VERSION)
FW_IMAGE := eezo$(FW_VERSION).bin

PYTHON := python3 -B
NATIVE := .obj/host/native

# Objects mirror source paths within each compilation context.
objects = $(addprefix $(1)/,$(2:.c=.o))

# Preserve the timestamp when flags and source selection haven't changed.
.obj/%/config: FORCE | check-dirs
	mkdir -p $(@D)
	printf '%s\n' '$(config)' > $@.new
	cmp -s $@.new $@ || mv $@.new $@
	rm -f $@.new

include shared/Makefile
include firmware/Makefile
include host/Makefile

# Never follow an output directory link into the source tree or an SD card.
check-dirs:
	for path in .obj ../out ../out/sdcard ../out/sdcard/zoib ../out/extras \
	            $(SDK) $(SDK)/include $(SDK)/lib $(SDK_FILES) $(CLI); do \
	    test ! -L "$$path" || { echo "Unsafe output link: $$path" >&2; exit 1; }; \
	done

ifneq ($(filter clean,$(MAKECMDGOALS)),)
ifneq ($(words $(MAKECMDGOALS)),1)
$(error run clean separately)
endif
endif
clean: check-dirs
	$(call step,CLEAN,.obj/ ../out/) rm -rf .obj $(SDK) ../out/sdcard ../out/extras
	rm -f $(CLI) ../out/zmod-live

help:
	@printf '%s\n' \
	    'make [verbose=1] [all|pedal|linux|libzoib|zoib|native|doc|release|clean]' \
	    '  pedal    SD tree and extras (bfin-elf-* on PATH, ../$(FW_IMAGE))' \
	    '  linux    Linux CLI and SDK (zlib, JACK headers; JACK optional at runtime)' \
	    '  release  Build and verify the distribution ZIP under ../release/' \
	    '  doc      Refresh tracked ../doc/packages/ guides (requires pedal inputs)' \
	    '  clean    Remove .obj/ and built deliverables under ../out/'
