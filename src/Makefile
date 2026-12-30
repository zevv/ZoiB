# Build from src/. Binaries go in ../out/; tracked documentation in ../doc/.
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
objects = $(addprefix $(1)/,$(2:.cc=.o))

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
	            $(SDK) $(SDK)/include $(SDK)/lib $(SDK_FILES) $(CLI) $(WIN_CLI) $(CLI).1 $(CLI).1.html; do \
	    test ! -L "$$path" || { echo "Unsafe output link: $$path" >&2; exit 1; }; \
	done

ifneq ($(filter clean,$(MAKECMDGOALS)),)
ifneq ($(words $(MAKECMDGOALS)),1)
$(error run clean separately)
endif
endif
clean: check-dirs
	$(call step,CLEAN,.obj/ ../out/) rm -rf .obj $(SDK) ../out/sdcard ../out/extras
	rm -f $(CLI) $(WIN_CLI) $(CLI).1 $(CLI).1.html ../out/zmod-live

help:
	@printf '%s\n' \
	    'make [verbose=1] [all|pedal|linux|windows|test-windows|test|libzoib|zoib|native|manual|man|doc|release|clean]' \
	    '  pedal    SD tree and extras (bfin-elf-* on PATH, ../$(FW_IMAGE))' \
	    '  linux    Linux CLI and SDK (zlib, JACK headers; JACK optional at runtime)' \
	    '  windows  $(WIN_CLI) ($(WIN_CC))' \
	    '  test-windows  wine64, ../test/windows.py' \
	    '  test     Build and run the host C tests from ../test/ (greatest)' \
	    '  release  Build and verify the distribution ZIP under ../release/' \
	    '  manual   ../doc/zoib.md' \
	    '  man      ../out/zoib.1 ../out/zoib.1.html (ronn)' \
	    '  doc      Refresh tracked ../doc/zoib.md and ../doc/packages/ guides (requires pedal inputs)' \
	    '  clean    Remove .obj/ and built deliverables under ../out/'
