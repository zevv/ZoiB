# Linux SDK and CLI share control objects. Both use the system zlib.
.PHONY: linux libzoib libzoibpatch zoib native
# Fixed paths: clean removes these outputs.
override CLI := ../out/zoib
override SDK := ../out/sdk
override BASE_FILES := $(SDK)/lib/libzoib.so $(SDK)/include/zoib.h $(SDK)/include/zoib_result.h
override PATCH_FILES := $(SDK)/lib/libzoibpatch.so $(SDK)/include/zoibpatch.h $(SDK)/include/zoibpatch_group.h
override SDK_FILES := $(BASE_FILES) $(PATCH_FILES)
HOSTCC ?= cc
HOSTCXX ?= c++
HOSTCFLAGS ?= -O2 -Wall -Wextra -Werror
HOST_FLAGS := $(HOSTCPPFLAGS) $(HOSTCFLAGS) -Ishared
CLI_LIBS := -lz -lm -ldl
SDK_FLAGS := $(HOST_FLAGS) -Ihost/libzoib/include
DSP_FLAGS := $(HOST_FLAGS) -DZOIB_HOST -Ifirmware/include -Ifirmware/native

include host/libzoib/Makefile
include host/libzoibpatch/Makefile
SDK_DIST := host/libzoib/Makefile shared/Makefile $(SDK_MAP) $(SDK_SRC) $(SDK_HEADERS) \
            host/libzoibpatch/Makefile host/libzoibpatch/exports.map $(PATCH_SRC) $(PATCH_HEADERS)
include host/zoib/Makefile
CATALOG_DIR := .obj/host/catalog
CATALOG_READER := $(CATALOG_DIR)/reader
CUSTOM := $(CATALOG_DIR)/custom.inc
PATCH_INCLUDES := -Ihost/libzoibpatch/include -I$(FW_DIR) -DZOIB_FW_VERSION=0x$(FW_VERSION) -I$(CATALOG_DIR)
CLI_INCLUDES := -Ihost/zoib -Ihost/libzoibpatch/include
include firmware/native/Makefile
NATIVE_CORE := $(addprefix firmware/native/,$(sources)) $(PROXY_SRC)
DSP_SRC := $(NATIVE_CORE) $(NATIVE_SRCS)
LIVE_SRC := $(addprefix firmware/native/,$(runner))

# The CLI uses JACK headers but loads the library only on demand.
PKG_CONFIG ?= pkg-config
JACK_CFLAGS = $(eval JACK_CFLAGS := $(shell $(PKG_CONFIG) --cflags jack))$(JACK_CFLAGS)
.obj/host/cli/config .obj/host/live/config: | check-jack
.PHONY: check-jack
check-jack:
	$(PKG_CONFIG) --exists jack || { echo 'JACK development files and pkg-config are required' >&2; exit 1; }

# No implicit C++ runtime. The C driver links every host binary and library.
host-compile = $(call step,HOSTCXX,$<) $(HOSTCXX) $(flags) $(CXX_MODE) -fvisibility-inlines-hidden

# $(call host-group,group,sources,compile flags,link libraries)
define host-group
$(1)_objs := $(call objects,.obj/host/$(1),$(2))
.obj/host/$(1)/config: private config = $$(HOSTCC) $$(HOSTCXX) $(CXX_MODE) $(3) $$(HOSTLDFLAGS) $(4) $(2)
$$($(1)_objs): private flags = $(3)
$$($(1)_objs): .obj/host/$(1)/%.o: %.cc
$$($(1)_objs):
	mkdir -p $$(@D)
	$$(host-compile) $$(module_flags) -MMD -MP -c $$< -o $$@
$$($(1)_objs): .obj/host/$(1)/config Makefile host/Makefile
# end host group
endef
$(eval $(call host-group,sdk,$(SDK_SRC),$(SDK_FLAGS) -Ihost/libzoib -fvisibility=hidden -ffunction-sections -fPIC))
$(eval $(call host-group,patchsdk,$(PATCH_SRC),$(SDK_FLAGS) $(PATCH_INCLUDES) -fvisibility=hidden -fPIC))
$(eval $(call host-group,native,$(DSP_SRC),$(DSP_FLAGS) -Ifirmware/lib -fPIC -fvisibility=hidden))
$(eval $(call host-group,cli,$(CLI_SRC),$(SDK_FLAGS) $(CLI_INCLUDES) -Ihost/zoib/linux -DZOIB_JACK $$(JACK_CFLAGS),$(CLI_LIBS)))
$(eval $(call host-group,live,$(LIVE_SRC),$(DSP_FLAGS) -Ihost/zoib/linux $$(JACK_CFLAGS)))
-include $(patchsdk_objs:.o=.d) $(sdk_objs:.o=.d) $(native_objs:.o=.d) $(cli_objs:.o=.d) $(live_objs:.o=.d)
include host/windows.mk
include host/test.mk

$(SDK)/lib/libzoib.so: $(sdk_objs) $(SDK_MAP)
	mkdir -p $(@D)
	$(call step,HOSTLD) $(HOSTCC) $(SDK_LINK) $(sdk_objs) $(HOSTLDFLAGS) -lz -lm -o $@

$(SDK)/lib/libzoibpatch.so: $(patchsdk_objs) $(SDK)/lib/libzoib.so host/libzoibpatch/Makefile host/libzoibpatch/exports.map
	mkdir -p $(@D)
	$(call step,HOSTLD) $(HOSTCC) $(PATCH_LINK) $(patchsdk_objs) $(HOSTLDFLAGS) -L$(SDK)/lib -lzoib -lm -o $@

$(SDK)/include/zoibpatch.h: host/libzoibpatch/include/zoibpatch.h
$(SDK)/include/zoibpatch_group.h: shared/zoibpatch_group.h
$(SDK)/include/zoib.h: host/libzoib/include/zoib.h
$(SDK)/include/zoib_result.h: shared/zoib_result.h
$(filter %.h,$(SDK_FILES)): | check-dirs
	mkdir -p $(@D)
	$(call step,COPY) cp $< $@

# Resolve helper references inside each module before combining modules. The
# registry uses the zmods section, so no defined symbol needs external linkage.
$(call objects,$(NATIVE),$(NATIVE_SRCS)): build/module.mk
$(NATIVE_GROUPS):
	mkdir -p $(@D)
	$(call step,HOSTLD) $(HOSTCC) -nostdlib -r $(filter %.o,$^) -o $@
	test "$$(nm --defined-only $@ | grep -c ' zmod_rec_')" = 1 || \
	    { echo '$@: expected exactly one module descriptor' >&2; exit 1; }
	objcopy --keep-global-symbol='' $@

DSP_OBJS := $(call objects,$(NATIVE),$(NATIVE_CORE)) $(NATIVE_GROUPS)
$(NATIVE)/libzhost.so: $(DSP_OBJS)
	$(call step,HOSTLD) $(HOSTCC) -shared -Wl,-z,defs $^ $(HOSTLDFLAGS) -lm -o $@

# Compile only module declarations. Neither a DSP host nor a Blackfin build
# is needed to describe modules, including pedal-only ones.
$(CATALOG_DIR)/config: private config = $(HOSTCC) $(HOSTCXX) $(DSP_FLAGS) $(CXX_MODE) $(HOSTLDFLAGS) $(MODULES)
$(CATALOG_DIR)/modules.inc: $(CATALOG_DIR)/config host/Makefile
	$(call step,GEN) { $(foreach m,$(MODULES),echo '#include "$(m)/metadata.h"';) \
	    echo 'static constexpr const zmod_spec *modules[] = {'; \
	    $(foreach m,$(MODULES),echo '&$(m)_meta::metadata,';) echo '};'; } > $@
$(CATALOG_READER): build/catalog.cc $(CATALOG_DIR)/modules.inc
	$(call step,HOSTCXX) $(HOSTCXX) $(CXX_MODE) $(DSP_FLAGS) -Ifirmware/lib -I$(module) -I$(CATALOG_DIR) \
	    -MMD -MP -MF $@.d -MT $@ -c $< -o $@.o
	$(call step,HOSTLD) $(HOSTCC) $@.o $(HOSTLDFLAGS) -o $@
-include $(CATALOG_READER).d
$(CUSTOM): $(CATALOG_READER) build/catalog.py build/package_docs.py build/zmods.py $(MODULE_READMES)
	$(call step,GEN) $(PYTHON) build/catalog.py $< $(MODULE_READMES) > $@.new
	mv $@.new $@

.obj/host/patchsdk/host/libzoibpatch/catalog.o: $(CUSTOM)
$(CLI): $(cli_objs) $(patchsdk_objs) $(sdk_objs) $(live_objs) $(DSP_OBJS)
	mkdir -p $(@D)
	$(call step,HOSTLD) $(HOSTCC) $^ $(HOSTLDFLAGS) $(CLI_LIBS) -Wl,-z,now -s -o $@

linux: libzoibpatch zoib
libzoib: $(BASE_FILES)
libzoibpatch: $(SDK_FILES)
zoib: $(CLI)
native: $(NATIVE)/libzhost.so

# The tracked Markdown and release build need no external formatter.
.PHONY: manual man
manual: $(CLI)
	$(call step,MANUAL,../doc/zoib.md) $(PYTHON) build/manual.py $(CLI) ../doc/zoib.md

man: manual
	$(call step,RONN,../out/zoib.1 ../out/zoib.1.html) set -e; \
	    tmp=$$(mktemp -d ../out/.man.XXXXXXXX); trap 'rm -rf "$$tmp"' EXIT; \
	    cp ../doc/zoib.md "$$tmp/zoib.1.ronn"; \
	    ronn --roff --html "$$tmp/zoib.1.ronn"; \
	    for file in zoib.1 zoib.1.html; do mv -fT "$$tmp/$$file" "../out/$$file"; done
