# Read each module in isolation. Keep link order deterministic.
MODULES :=
MODULE_OBJS :=
ASM_OBJS :=
ADAPTER_OBJS :=
NATIVE_GROUPS :=
NATIVE_READMES :=
NATIVE_SRCS :=
PEDAL_ONLY :=

$(foreach manifest,$(wildcard $(module)/*/Makefile),$(eval include build/module.mk))
MODULE_ELFS := $(addprefix $(PACKAGE)/modules/,$(addsuffix .elf,$(MODULES)))

$(ASM_OBJS): $(PACKAGE)/%.o: %.S $(B)/config build/module.mk firmware/packages/module/Makefile
	mkdir -p $(@D)
	$(call step,AS,$<) bfin-elf-gcc $(module_flags) -MMD -MP -c $< -o $@
-include $(ASM_OBJS:.o=.d)

$(MODULE_GRAPH): $(GRAPH_ADAPTERS) firmware/packages/Makefile
	rm -f $@
	$(call step,AR) bfin-elf-ar rcs $@ $(GRAPH_ADAPTERS)

# Validate the complete module, not individual translation units.
$(MODULE_ELFS:.elf=.ok): $(PROXY_OBJS) $(ABI) build/zmods.py build/syms.py build/image.py build/module.mk firmware/packages/module/Makefile
	mkdir -p $(@D)
	$(call step,CHECK,$(module)/$(@F:.ok=)) $(PYTHON) build/zmods.py --root $(module)/$(@F:.ok=) \
	    --dsp $(dsp) --allow $(PROXY_OBJS) $(support)
	touch $@
