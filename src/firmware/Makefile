# The resident, SD loader and packages compile shared sources with different flags.
.PHONY: pedal check-base
VENDOR ?= ../$(FW_IMAGE)
B := .obj/resident
STAGE := .obj/stage1
PACKAGE := .obj/packages
IMAGE := $(B)/$(FW_IMAGE)
ELF := $(B)/zoib.elf
HOOKMAP := $(B)/hookmap.json
SYMBOLS := $(B)/fwsyms.ld $(B)/zoib-resident.ld
ABI := $(FW_DIR)/layout.py $(FW_DIR)/fw.sym build/base.py shared/zmod_variant.h
LDSCRIPT := firmware/ld/zoib.ld

include firmware/boot/Makefile
include firmware/zpk/Makefile
RESIDENT_OBJS := $(call objects,$(B),firmware/lib/zinfo.cc $(addprefix firmware/boot/,$(resident)))
LOADER := $(call objects,$(STAGE),$(addprefix firmware/boot/,$(loader)) $(ZPK_SRC) \
          $(addprefix firmware/zpk/,$(sources)) firmware/boot/zgraph.cc)
# Match the pinned R2 flash image with GCC 14.2's C++ front end.
$(RESIDENT_OBJS): private BFIN_CFLAGS += -fno-finite-loops
$(B)/firmware/boot/zoib_sd.o: private BFIN_CFLAGS += -fno-strong-eval-order
$(STAGE)/firmware/boot/zoib_sd.o: private BFIN_CFLAGS += -DZOIB_SD_MONITOR
$(STAGE)/firmware/boot/install.o: private BFIN_CFLAGS += -gdwarf-4

# Long calls keep section sizes independent of placement. The resident cannot use .bss.
BFIN_CFLAGS := -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -nostdinc \
    -mlong-calls -fno-common -fno-tree-loop-distribute-patterns -fno-merge-constants \
    -fno-zero-initialized-in-bss -ffunction-sections -fdata-sections \
    -Ifirmware/include -Ifirmware/lib -Ishared -I$(B)
BFIN_LDFLAGS := -nostdlib --gc-sections --no-relax -L $(B)
# Sizing and packing use sections, not ELF load segments. Keep the final resident link checked.
INTERMEDIATE_LDFLAGS := --no-warn-rwx-segments

include firmware/packages/Makefile

# Check the stock image even when an incremental build sees an older timestamp.
check-base:
	$(call step,CHECK,$(VENDOR)) $(PYTHON) build/base.py '$(VENDOR)'
$(B)/config: | check-base
$(B)/config: private config := $(FW_VERSION) $(BFIN_CFLAGS) $(CXX_MODE) $(BFIN_LDFLAGS) $(VENDOR)

$(RESIDENT_OBJS): $(B)/%.o: %.cc
$(LOADER): $(STAGE)/%.o: %.cc
$(filter-out $(MODULE_OBJS) $(ADAPTER_OBJS),$(PACKAGE_OBJS)): $(PACKAGE)/%.o: %.cc
BFIN_OBJS := $(RESIDENT_OBJS) $(LOADER) $(PACKAGE_OBJS)
$(filter-out $(MODULE_OBJS),$(BFIN_OBJS)): private BFIN_CFLAGS += -Os
$(BFIN_OBJS): $(B)/fwsyms.h $(B)/fwlayout.h $(B)/config Makefile firmware/Makefile
$(PACKAGE_OBJS): firmware/packages/Makefile
$(MODULE_OBJS) $(ADAPTER_OBJS): build/module.mk firmware/packages/module/Makefile
# The package linker rejects orphan sections (including constructors) and
# unresolved symbols. Never add implicit runtime libraries or startup files.
$(BFIN_OBJS):
	mkdir -p $(@D)
	$(call step,CXX,$<) bfin-elf-g++ $(BFIN_CFLAGS) $(CXX_MODE) $(module_flags) -MMD -MP -c $< -o $@
-include $(BFIN_OBJS:.o=.d)

$(B)/fwsyms.ld $(B)/fwsyms.h $(B)/fwlayout.h &: $(ABI) build/syms.py $(B)/config
	$(call step,GEN,$(B)/fwsyms.ld $(B)/fwsyms.h $(B)/fwlayout.h) $(PYTHON) build/syms.py $(B)

$(STAGE)/stage1.ld: firmware/boot/stage1.ld firmware/boot/stage1.h firmware/boot/zoib.h $(B)/config firmware/Makefile
	mkdir -p $(@D)
	$(call step,CPP) bfin-elf-gcc -E -P -undef -x assembler-with-cpp $< -o $@

$(STAGE)/stage1.elf: $(LOADER) $(STAGE)/stage1.ld $(SYMBOLS) firmware/boot/Makefile firmware/zpk/Makefile shared/Makefile
	$(call step,LD) bfin-elf-ld $(BFIN_LDFLAGS) $(INTERMEDIATE_LDFLAGS) --orphan-handling=error -T $(STAGE)/stage1.ld -o $@ $(LOADER)

# First link measures live sections; the second packs them and verifies the plan.
RESIDENT_LDFLAGS := $(BFIN_LDFLAGS) --defsym __zoib_fw_version=0x$(FW_VERSION)
$(B)/p1/place.ld: $(ABI) build/place.py $(B)/config
	$(call step,GEN) $(PYTHON) build/place.py pass1 --out $(B)/p1

$(B)/pass1.map: $(RESIDENT_OBJS) firmware/boot/Makefile $(LDSCRIPT) $(B)/fwsyms.ld $(B)/p1/place.ld
	$(call step,LD,$(B)/pass1.elf) bfin-elf-ld $(RESIDENT_LDFLAGS) $(INTERMEDIATE_LDFLAGS) -L $(B)/p1 -T $(LDSCRIPT) -Map $@ -o $(B)/pass1.elf $(RESIDENT_OBJS)

$(B)/p2/place.ld $(B)/p2/place.json &: $(B)/pass1.map $(ABI) $(VENDOR) build/place.py build/image.py build/ldr.py
	$(call step,PLACE,$(B)/p2/place.ld) $(PYTHON) build/place.py pack --vendor $(VENDOR) --map1 $< --out $(B)/p2

$(ELF): $(RESIDENT_OBJS) $(LDSCRIPT) $(B)/fwsyms.ld $(B)/p2/place.ld $(B)/p2/place.json
	$(call step,LD) bfin-elf-ld $(RESIDENT_LDFLAGS) -L $(B)/p2 -T $(LDSCRIPT) -Map $(B)/zoib.map -o $@ $(RESIDENT_OBJS)
	$(call step,CHECK,$(B)/zoib.map) $(PYTHON) build/place.py verify --json $(B)/p2/place.json --map2 $(B)/zoib.map $(quiet)

$(IMAGE) $(HOOKMAP) $(B)/zoib-resident.ld &: $(ELF) $(VENDOR) $(ABI) $(B)/p2/place.json build/mkimage.py \
        build/hooks.py build/zmods.py build/ldr.py build/image.py build/wire.py
	$(call step,IMAGE,$(IMAGE)) $(PYTHON) build/mkimage.py --vendor $(VENDOR) --place $(B)/p2/place.json --elf $(ELF) \
	    --out $(IMAGE) --hookmap $(HOOKMAP) --defs $(B)/zoib-resident.ld $(quiet)
