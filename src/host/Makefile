# The SDK and CLI share control objects. Both use the system zlib.
.PHONY: linux libzoib zoib native
# Fixed paths: clean removes these outputs.
override HOST_TOOLS := ../out/zoib ../out/zmod-live
override SDK := ../out/sdk
HOSTCC ?= cc
HOSTCFLAGS ?= -O2 -Wall -Wextra -Werror
HOST_FLAGS := $(HOSTCPPFLAGS) $(HOSTCFLAGS) -Ishared
SDK_FLAGS := $(HOST_FLAGS) -std=c11 -Ihost/libzoib/include -Ihost/clock
DSP_FLAGS := $(HOST_FLAGS) -DZOIB_HOST -Ifirmware/include -Ifirmware/native

include host/libzoib/Makefile
SDK_SRC := $(addprefix host/libzoib/,$(sources)) $(LINK_SRC) $(ZPK_SRC) host/clock/linux.c
include host/zoib/Makefile
CLI_SRC := $(addprefix host/zoib/,$(sources))
include firmware/native/Makefile
NATIVE_CORE := $(addprefix firmware/native/,$(sources)) $(PROXY_SRC)
DSP_SRC := $(NATIVE_CORE) $(NATIVE_SRCS)
LIVE_SRC := $(addprefix firmware/native/,$(runner))

# Expand JACK settings only for the two executables, not for the SDK or docs.
PKG_CONFIG ?= pkg-config
JACK_CFLAGS = $(eval JACK_CFLAGS := $(shell $(PKG_CONFIG) --cflags jack))$(JACK_CFLAGS)
JACK_LIBS = $(eval JACK_LIBS := $(shell $(PKG_CONFIG) --libs jack))$(JACK_LIBS)
.obj/host/cli/config .obj/host/live/config: | check-jack
.PHONY: check-jack
check-jack:
	$(PKG_CONFIG) --exists jack || { echo 'JACK development files and pkg-config are required' >&2; exit 1; }

# $(call host-group,group,sources,compile flags,link libraries)
define host-group
$(1)_objs := $(call objects,.obj/host/$(1),$(2))
.obj/host/$(1)/config: private config = $$(HOSTCC) $(3) $$(HOSTLDFLAGS) $(4) $(2)
$$($(1)_objs): private flags = $(3)
$$($(1)_objs): .obj/host/$(1)/%.o: %.c .obj/host/$(1)/config Makefile host/Makefile
	mkdir -p $$(@D)
	$$(call step,HOSTCC,$$<) $$(HOSTCC) $$(flags) $$(module_flags) -MMD -MP -c $$< -o $$@
endef
$(eval $(call host-group,sdk,$(SDK_SRC),$(SDK_FLAGS) -Ihost/libzoib -fvisibility=hidden -ffunction-sections -fPIC))
$(eval $(call host-group,native,$(DSP_SRC),$(DSP_FLAGS) -std=c99 -Ifirmware/lib -fPIC -fvisibility=hidden))
$(eval $(call host-group,cli,$(CLI_SRC),$(SDK_FLAGS) -Ihost/zoib -Ihost/zoib/linux -I$(FW_DIR) -DZOIB_FW_VERSION=0x$(FW_VERSION) -I$(NATIVE) $$(JACK_CFLAGS),$$(JACK_LIBS)))
$(eval $(call host-group,live,$(LIVE_SRC),$(DSP_FLAGS) -std=c11 $$(JACK_CFLAGS),$$(JACK_LIBS)))
-include $(sdk_objs:.o=.d) $(native_objs:.o=.d) $(cli_objs:.o=.d) $(live_objs:.o=.d)

$(SDK)/lib/libzoib.so: $(sdk_objs)
	mkdir -p $(@D)
	$(call step,HOSTLD) $(HOSTCC) -shared -Wl,-z,defs,--gc-sections $^ $(HOSTLDFLAGS) -lz -o $@

$(SDK)/include/zoib.h: host/libzoib/include/zoib.h | $(SDK)/include/zoib_result.h
$(SDK)/include/zoib_result.h: shared/zoib_result.h
$(SDK)/include/zoib.h $(SDK)/include/zoib_result.h: | check-dirs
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

$(NATIVE)/native.inc: $(NATIVE)/libzhost.so build/catalog.py build/package_docs.py build/zhost.py build/zmods.py $(NATIVE_READMES)
	$(call step,GEN) $(PYTHON) build/catalog.py $< $(NATIVE_READMES) > $@.new
	mv $@.new $@

.obj/host/cli/host/zoib/catalog.o: $(NATIVE)/native.inc
../out/zoib: $(cli_objs) $(sdk_objs)
	mkdir -p $(@D)
	$(call step,HOSTLD) $(HOSTCC) $^ $(HOSTLDFLAGS) -lz -lm $(JACK_LIBS) -Wl,-z,now -s -o $@

../out/zmod-live: $(live_objs) $(DSP_OBJS)
	mkdir -p $(@D)
	$(call step,HOSTLD) $(HOSTCC) $^ $(HOSTLDFLAGS) -lm $(JACK_LIBS) -Wl,-z,now -s -o $@

linux: libzoib zoib
libzoib: $(SDK)/lib/libzoib.so $(SDK)/include/zoib.h
zoib: $(HOST_TOOLS)
native: $(NATIVE)/libzhost.so
