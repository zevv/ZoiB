# Host test runners on greatest: make test builds and runs each one.
# Run one runner with make test/NAME, one test with .obj/host/test/NAME/NAME -t TEST.
# Output goes to .obj/host/test/NAME/NAME.log, shown on failure; verbose=1
# runs each runner with -v and prints its output.
.PHONY: test
TEST_DIR := .obj/host/test
TEST_FLAGS := $(HOST_FLAGS) -std=c11 -Wall -Wextra -Werror -UNDEBUG
# Include paths of firmware code built for the host, and of the SDK.
TEST_FW := -DZOIB_HOST -Ifirmware/include -Ifirmware/native
TEST_SDK := -Ihost/libzoib -Ihost/libzoib/include
# Files in the library column are prerequisites; the link uses only its flags.
TEST_ZOIB := $(SDK)/lib/libzoib.so -L$(SDK)/lib -lzoib -Wl,-rpath,$(abspath $(SDK)/lib)
TEST_GC := -Wl,--gc-sections
TEST_ZHOST := $(NATIVE)/libzhost.so -L$(NATIVE) -lzhost -Wl,-rpath,$(abspath $(NATIVE))

# Sources under ../test/ compile to $(TEST_DIR)/NAME/test/, the rest mirror src/.
define test-cc
mkdir -p $(@D)
$(call step,HOSTCC,$<) $(HOSTCC) $(flags) $(source_flags) -MMD -MP -c $< -o $@
endef

# $(call test-source-flags,name,SOURCE:FLAG ...)
test-source-flags = $(foreach p,$(2),$(eval $(call objects,$(TEST_DIR)/$(1),$(patsubst \
    ../%,%,$(word 1,$(subst :, ,$(p))))): private source_flags += $(word 2,$(subst :, ,$(p)))))

# $(call host-test,name,sources,compile flags,link libraries and files,SOURCE:FLAG ...)
define host-test
$(1)_test_objs := $$(call objects,$(TEST_DIR)/$(1),$$(patsubst ../%,%,$(2)))
$(TEST_DIR)/$(1)/config: private config = $$(HOSTCC) $(TEST_FLAGS) $(3) $$(HOSTLDFLAGS) $(4) $(2) $(5)
$$($(1)_test_objs): private flags = $(TEST_FLAGS) $(3)
$$(filter $(TEST_DIR)/$(1)/test/%,$$($(1)_test_objs)): $(TEST_DIR)/$(1)/test/%.o: ../test/%.c \
        $(TEST_DIR)/$(1)/config Makefile host/Makefile host/test.mk
	$$(test-cc)
$$(filter-out $(TEST_DIR)/$(1)/test/%,$$($(1)_test_objs)): $(TEST_DIR)/$(1)/%.o: %.c \
        $(TEST_DIR)/$(1)/config Makefile host/Makefile host/test.mk
	$$(test-cc)
$$(call test-source-flags,$(1),$(5))
-include $$($(1)_test_objs:.o=.d)
$(TEST_DIR)/$(1)/$(1): $$($(1)_test_objs) $(filter-out -%,$(4))
	$$(call step,HOSTLD) $$(HOSTCC) $$($(1)_test_objs) $$(HOSTLDFLAGS) $(filter -%,$(4)) -o $$@
.PHONY: test/$(1)
test/$(1): $(TEST_DIR)/$(1)/$(1)
	$$(call step,TEST,$(1)) $(if $(filter 1,$(verbose)),$$< -v,$$< > $$<.log 2>&1 || { cat $$<.log; exit 1; })
test: test/$(1)
endef

# One line per runner. Modules on the native host; the IR cooker and the Conv engine.
$(eval $(call host-test,modules,../test/modules.c,$(TEST_FW),$(TEST_ZHOST) -lm))
$(eval $(call host-test,ir,../test/ir.c host/libzoib/ir.c,$(TEST_SDK),-lm))
$(eval $(call host-test,conv,../test/conv.c ../test/conv-cache.c,$(TEST_FW) -Ifirmware/lib -Ifirmware/packages/module/conv,-lm,../test/conv.c:-fsanitize=thread))
# SDK and CLI.
$(eval $(call host-test,clock,../test/clock.c,$(TEST_SDK),$(TEST_ZOIB)))
$(eval $(call host-test,graph,../test/graph.c host/libzoib/patch/graph.c,$(TEST_SDK) -Ihost/libzoib/patch,))
$(eval $(call host-test,display,../test/display.c host/libzoib/panel.c host/libzoib/display.c host/libzoib/render.c host/zoib/display.c host/zoib/render.c,$(TEST_FW) $(TEST_SDK),))
$(eval $(call host-test,metrics,../test/metrics.c host/libzoib/session.c host/libzoib/metrics.c shared/wire/zlink.c shared/zpk/zpk.c,$(TEST_FW) $(TEST_SDK) -ffunction-sections,$(TEST_GC) -lz))
$(eval $(call host-test,reset,../test/reset.c host/libzoib/session.c host/libzoib/monitor.c shared/wire/zlink.c,$(TEST_FW) $(TEST_SDK) -ffunction-sections,$(TEST_GC) -lz))
# SD, services and the package loader.
$(eval $(call host-test,asset,../test/asset.c,$(TEST_FW) -Ifirmware/lib,))
$(eval $(call host-test,sd,../test/sd.c,$(TEST_FW),))
$(eval $(call host-test,sdmidi,../test/sdmidi.c,$(TEST_FW),-lz))
$(eval $(call host-test,powf,../test/powf.c,$(TEST_FW),))

# Case 0 of ../test/metric-fail.c compiles; every other case must not.
METRIC_FAIL = $(HOSTCC) $(TEST_FLAGS) $(TEST_FW) -fsyntax-only -DCASE=$(1) $< 2>/dev/null
.PHONY: test/metric-fail
test/metric-fail: ../test/metric-fail.c firmware/include/zpackage.h firmware/include/zmod.h
	$(call step,TEST,metric-fail) $(call METRIC_FAIL,0) || { echo "metric-fail: case 0 failed"; exit 1; }
	for n in 1 2 3 4 5 6 7 8 9; do \
	    ! $(call METRIC_FAIL,$$n) || { echo "metric-fail: case $$n compiled"; exit 1; }; done
test: test/metric-fail

# The loader takes the stock code range from fwlayout.h, generated as for the firmware build.
$(TEST_DIR)/fwlayout/fwlayout.h: $(ABI) build/syms.py
	$(call step,GEN,$@) $(PYTHON) build/syms.py $(@D)
$(eval $(call host-test,zpk,../test/zpk.c shared/zpk/zpk.c firmware/zpk/load.c firmware/zpk/hooks.c firmware/zpk/zpk_hooks.c firmware/boot/interfaces.c,$(TEST_FW) -I$(TEST_DIR)/fwlayout,-lz))
$(zpk_test_objs): $(TEST_DIR)/fwlayout/fwlayout.h
