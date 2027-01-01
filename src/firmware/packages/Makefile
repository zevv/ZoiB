# Services and system packages are explicit; only DSP modules are discovered.
service := firmware/packages/service
system := firmware/packages/system
module := firmware/packages/module

include $(service)/monitor/Makefile
MONITOR := $(call objects,$(PACKAGE),$(addprefix $(service)/monitor/,$(sources)) $(LINK_SRC))
include $(service)/panel/Makefile
PANEL := $(call objects,$(PACKAGE),$(addprefix $(service)/panel/,$(sources)))
include $(service)/sdmidi/Makefile
SDMIDI := $(call objects,$(PACKAGE),$(addprefix $(service)/sdmidi/,$(sources)))
include $(service)/patchmid/Makefile
PATCHMID := $(call objects,$(PACKAGE),$(addprefix $(service)/patchmid/,$(sources)))
include $(system)/sram/Makefile
SRAM := $(call objects,$(PACKAGE),$(addprefix $(system)/sram/,$(sources)))
include $(system)/powf/Makefile
POWF := $(call objects,$(PACKAGE),$(addprefix $(system)/powf/,$(sources)))
include $(system)/unity/Makefile
UNITY := $(call objects,$(PACKAGE),$(addprefix $(system)/unity/,$(sources)))
include $(system)/plan/Makefile
PLAN := $(call objects,$(PACKAGE),$(addprefix $(system)/plan/,$(sources)))
include $(system)/zbase/Makefile
PROXY_SRC := $(addprefix $(system)/zbase/,$(proxy))
PROXY_OBJS := $(call objects,$(PACKAGE),$(PROXY_SRC))
BASE_OBJS := $(call objects,$(PACKAGE),$(addprefix $(system)/zbase/,$(sources)))
BOOTSTRAP := $(call objects,$(PACKAGE),$(addprefix $(system)/zbase/,$(bootstrap)))

# Asset users share the runtime filesystem, not the SDMIDI protocol.
MODULE_ADAPTER := $(PACKAGE)/$(module)/import_module.o
GRAPH_ADAPTERS := $(addprefix $(PACKAGE)/$(module)/,import_time.o import_clock.o import_history.o)
MODULE_GRAPH := $(PACKAGE)/$(module)/libzgraph.a
ASSET := $(PACKAGE)/$(module)/import_asset.o
include firmware/packages/module/Makefile

PACKAGE_CODE := $(MONITOR) $(PANEL) $(SDMIDI) $(PATCHMID) $(SRAM) $(POWF) $(UNITY) $(PLAN) $(BASE_OBJS) \
                $(MODULE_OBJS) $(ADAPTER_OBJS) $(ASSET)
PACKAGE_OBJS := $(PACKAGE_CODE) $(BOOTSTRAP) $(MODULE_ADAPTER) $(GRAPH_ADAPTERS)
# Only ZPK inputs have their writable tail zeroed by the loader. Retain the
# interface types and prevent jump tables from introducing ABS32 in TEXT.
$(PACKAGE_OBJS): private BFIN_CFLAGS += -fzero-initialized-in-bss -gdwarf-4
$(PACKAGE_CODE): private BFIN_CFLAGS += -fno-jump-tables

SERVICE_ELFS := $(addprefix $(PACKAGE)/,monitor.elf panel.elf sdmidi.elf patchmid.elf sram.elf powf.elf unity.elf plan.elf)
$(PACKAGE)/monitor.elf: $(MONITOR) $(service)/monitor/Makefile
$(PACKAGE)/panel.elf: $(PANEL) $(service)/panel/Makefile
$(PACKAGE)/sdmidi.elf: $(SDMIDI) $(service)/sdmidi/Makefile
$(PACKAGE)/patchmid.elf: $(PATCHMID) $(service)/patchmid/Makefile
$(PACKAGE)/sram.elf: $(SRAM) $(system)/sram/Makefile
$(PACKAGE)/powf.elf: $(POWF) $(system)/powf/Makefile
$(PACKAGE)/unity.elf: $(UNITY) $(system)/unity/Makefile
$(PACKAGE)/plan.elf: $(PLAN) $(system)/plan/Makefile
$(PACKAGE)/zbase.elf: $(BOOTSTRAP) $(BASE_OBJS) $(system)/zbase/Makefile
$(MODULE_ELFS) $(PACKAGE)/zbase.elf: firmware/boot/zpk-module.ld
$(SERVICE_ELFS): firmware/boot/zpk.ld

# Host link anchor only. The loader chooses the runtime placement.
PACKAGE_ELFS := $(SERVICE_ELFS) $(PACKAGE)/zbase.elf $(MODULE_ELFS)
$(PACKAGE_ELFS): $(SYMBOLS) firmware/packages/Makefile
	mkdir -p $(@D)
	$(call step,LD) bfin-elf-ld $(INTERMEDIATE_LDFLAGS) -nostdlib --no-relax --emit-relocs --orphan-handling=error -L $(B) \
	    --defsym ZPK_BASE=0xff8000 -T $(filter firmware/boot/%.ld,$^) -o $@ $(filter %.o %.a,$^)

# One admission pass supplies the SD tree, guides and release inventory.
.PHONY: doc docs release
docs: doc
bundle := $(filter release,$(MAKECMDGOALS))
card := $(filter all pedal release,$(or $(MAKECMDGOALS),all))
guides := $(filter doc docs,$(MAKECMDGOALS))
destinations := $(if $(card),../out/sdcard/ ../out/extras/) $(if $(guides),../doc/packages/) $(if $(bundle),../release/)
pedal doc release &: $(IMAGE) $(HOOKMAP) $(STAGE)/stage1.elf $(PACKAGE_ELFS) $(if $(bundle),zoib windows) $(if $(guides),manual)
	$(call step,PUBLISH,$(strip $(destinations))) $(PYTHON) build/publish.py \
	    --image $(IMAGE) --hookmap $(HOOKMAP) --vendor $(VENDOR) --stage1 $(STAGE)/stage1.elf \
	    --packages $(PACKAGE) --modules $(MODULES) $(if $(card),--pedal) \
	    $(if $(guides),--docs) $(if $(or $(guides),$(bundle)),--pedal-only $(PEDAL_ONLY)) \
	    $(if $(bundle),--release $(NATIVE)/libzhost.so $(CLI) $(WIN_CLI) --sdk $(SDK_DIST)) $(if $(and $(bundle),$(step)),,$(quiet))
