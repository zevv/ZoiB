# Snapshot one leaf Makefile before reading the next one.
sources :=
adapters :=
pedal_only := no
assets := no
include $(manifest)

dir := $(dir $(manifest))
name := $(notdir $(patsubst %/,%,$(dir)))
ifeq ($(filter yes:yes yes:no no:yes no:no,$(pedal_only):$(assets)),)
$(error $(manifest): pedal_only and assets must be yes or no)
endif
ifeq ($(filter %.c,$(sources)),)
$(error $(manifest): sources must include a C file)
endif
ifneq ($(strip $(filter-out %.c %.S,$(sources)) $(filter-out %.c,$(adapters))),)
$(error $(manifest): expected C or assembly sources and C adapters)
endif
files := $(sources) $(adapters)
ifneq ($(strip $(filter /%,$(files)) $(findstring ./,$(files)) $(findstring //,$(files))),)
$(error $(manifest): use paths relative to the module directory)
endif
ifneq ($(words $(files)),$(words $(sort $(basename $(files)))))
$(error $(manifest): multiple inputs for the same object)
endif

c_src := $(addprefix $(dir),$(filter %.c,$(sources)))
core := $(call objects,$(PACKAGE),$(c_src))
asm := $(addprefix $(PACKAGE)/$(dir),$(patsubst %.S,%.o,$(filter %.S,$(sources))))
aux := $(call objects,$(PACKAGE),$(addprefix $(dir),$(adapters)))
elf := $(PACKAGE)/modules/$(name).elf

MODULES += $(name)
MODULE_OBJS += $(core)
ASM_OBJS += $(asm)
ADAPTER_OBJS += $(aux)
$(core) $(aux): $(PACKAGE)/%.o: %.c $(manifest)
$(asm): $(manifest)
$(core) $(asm) $(aux): private module_flags := -I$(dir)
asset_obj :=
ifeq ($(assets),yes)
asset_obj := $(ASSET)
$(aux): private module_flags += -I$(service)/sdmidi
endif

# The time archive must be last. Only referenced wrappers introduce imports.
$(elf): $(MODULE_ADAPTER) $(core) $(aux) $(asm) $(asset_obj) $(if $(asset_obj),$(FS)) $(MODULE_TIME) | $(elf:.elf=.ok)
$(elf:.elf=.ok): $(core) $(asm) $(aux) $(asset_obj)
$(elf:.elf=.ok): private dsp := $(core) $(asm)
$(elf:.elf=.ok): private support := $(aux) $(asset_obj)

ifeq ($(pedal_only),yes)
PEDAL_ONLY += $(name)
else
ifneq ($(strip $(asm) $(aux) $(asset_obj)),)
$(error $(manifest): Blackfin assembly, adapters and SD assets require pedal_only := yes)
endif
native := $(NATIVE)/modules/$(name).o
NATIVE_GROUPS += $(native)
NATIVE_READMES += $(dir)README.md
NATIVE_SRCS += $(c_src)
$(call objects,$(NATIVE),$(c_src)): private module_flags := -I$(dir)
$(native): $(call objects,$(NATIVE),$(c_src)) $(manifest) build/module.mk
endif
