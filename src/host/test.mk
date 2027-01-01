# Host test runners on greatest: make test builds and runs each one.
# Run one runner with make test/NAME, one test with .obj/host/test/NAME/NAME -t TEST.
# Output goes to .obj/host/test/NAME/NAME.log, shown on failure; verbose=1
# runs each runner with -v and prints its output.
.PHONY: test
TEST_DIR := .obj/host/test
TEST_FLAGS := $(HOST_FLAGS) -Wall -Wextra -Werror -UNDEBUG
# Include paths of firmware code built for the host, and of the SDK.
TEST_FW := -DZOIB_HOST -Ifirmware/include -Ifirmware/native
TEST_SDK := -Ihost/libzoib -Ihost/libzoib/include
# Files in the library column are prerequisites; the link uses only its flags.
TEST_ZOIB := $(SDK)/lib/libzoib.so -L$(SDK)/lib -lzoib -Wl,-rpath,$(abspath $(SDK)/lib)
TEST_PATCH := $(SDK)/lib/libzoibpatch.so -L$(SDK)/lib -lzoibpatch -Wl,-rpath,$(abspath $(SDK)/lib)
TEST_GC := -Wl,--gc-sections
TEST_ZHOST := $(NATIVE)/libzhost.so -L$(NATIVE) -lzhost -Wl,-rpath,$(abspath $(NATIVE))

# Sources under ../test/ compile to $(TEST_DIR)/NAME/test/, the rest mirror src/.
define test-cc
mkdir -p $(@D)
$(host-compile) $(source_flags) -MMD -MP -c $< -o $@
endef

# $(call test-source-flags,name,SOURCE:FLAG ...)
test-source-flags = $(foreach p,$(2),$(eval $(call objects,$(TEST_DIR)/$(1),$(patsubst \
    ../%,%,$(word 1,$(subst :, ,$(p))))): private source_flags += $(word 2,$(subst :, ,$(p)))))

# $(call host-test,name,sources,compile flags,link libraries and files,SOURCE:FLAG ...)
define host-test
$(1)_test_objs := $$(call objects,$(TEST_DIR)/$(1),$$(patsubst ../%,%,$(2)))
$(TEST_DIR)/$(1)/config: private config = $$(HOSTCC) $$(HOSTCXX) $(CXX_MODE) $(TEST_FLAGS) $(3) $$(HOSTLDFLAGS) $(4) $(2) $(5)
$$($(1)_test_objs): private flags = $(TEST_FLAGS) $(3)
$$(filter $(TEST_DIR)/$(1)/test/%,$$($(1)_test_objs)): $(TEST_DIR)/$(1)/test/%.o: ../test/%.cc
$$(filter-out $(TEST_DIR)/$(1)/test/%,$$($(1)_test_objs)): $(TEST_DIR)/$(1)/%.o: %.cc
$$($(1)_test_objs):
	$$(test-cc)
$$($(1)_test_objs): $(TEST_DIR)/$(1)/config Makefile host/Makefile host/test.mk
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
$(eval $(call host-test,modules,../test/modules.cc,$(TEST_FW),$(TEST_ZHOST) -lm))
$(eval $(call host-test,history,../test/history.cc,$(TEST_FW),$(TEST_ZHOST)))
$(eval $(call host-test,ir,../test/ir.cc host/libzoib/ir.cc,$(TEST_SDK),-lm))
$(eval $(call host-test,conv,../test/conv.cc ../test/conv-cache.cc,$(TEST_FW) -Ifirmware/lib -Ifirmware/packages/module/conv,-lm,../test/conv.cc:-fsanitize=thread))
# SDK and CLI.
$(eval $(call host-test,clock,../test/clock.cc,$(TEST_SDK),$(TEST_ZOIB)))
# Export the fake libzoib reads to the real patch library.
$(eval $(call host-test,patchmodel,../test/patchmodel.cc,-Ihost/libzoibpatch/include -Ihost/libzoib/include,$(TEST_PATCH) -rdynamic))
$(eval $(call host-test,graph,../test/graph.cc host/libzoib/patch/graph.cc,$(TEST_SDK) -Ihost/libzoib/patch,))
$(eval $(call host-test,params,../test/params.cc host/libzoib/patch/patch.cc,$(TEST_SDK) -ffunction-sections,$(TEST_GC) -lz))
$(eval $(call host-test,display,../test/display.cc host/libzoib/panel.cc host/libzoib/display.cc host/libzoib/render.cc host/zoib/display.cc host/zoib/render.cc,$(TEST_FW) $(TEST_SDK),))
$(eval $(call host-test,metrics,../test/metrics.cc host/libzoib/session.cc host/libzoib/metrics.cc shared/wire/zlink.cc shared/zpk/zpk.cc,$(TEST_FW) $(TEST_SDK) -ffunction-sections,$(TEST_GC) -lz))
$(eval $(call host-test,sd-client,../test/sd-client.cc host/libzoib/sd.cc,$(TEST_SDK) -ffunction-sections,$(TEST_GC) -lz))
$(eval $(call host-test,inventory,../test/inventory.cc host/libzoib/monitor.cc shared/zpk/zpk.cc,$(TEST_SDK) -ffunction-sections,$(TEST_GC)))
$(eval $(call host-test,reset,../test/reset.cc host/libzoib/session.cc host/libzoib/monitor.cc shared/wire/zlink.cc,$(TEST_FW) $(TEST_SDK) -ffunction-sections,$(TEST_GC) -lz))
# SD, services and the package loader.
$(eval $(call host-test,asset,../test/asset.cc,$(TEST_FW) -Ifirmware/lib,))
$(eval $(call host-test,sd,../test/sd.cc,$(TEST_FW),))
$(eval $(call host-test,sdmidi,../test/sdmidi.cc,$(TEST_FW),-lz))
$(eval $(call host-test,powf,../test/powf.cc,$(TEST_FW),))

# Case 0 of ../test/metric-fail.cc compiles; every other case must not.
METRIC_FAIL = $(HOSTCXX) $(CXX_MODE) $(TEST_FLAGS) $(TEST_FW) -fsyntax-only -DCASE=$(1) $<
.PHONY: test/metric-fail
test/metric-fail: ../test/metric-fail.cc firmware/include/zpackage.h firmware/include/zmod.h
	$(call step,TEST,metric-fail) $(call METRIC_FAIL,0) || { echo "metric-fail: case 0 failed"; exit 1; }
	for n in 1 2 3 4 5 6 7 8 9; do \
	    ! $(call METRIC_FAIL,$$n) 2>/dev/null || { echo "metric-fail: case $$n compiled"; exit 1; }; done
test: test/metric-fail

# The loader takes the stock code range from fwlayout.h, generated as for the firmware build.
$(TEST_DIR)/fwlayout/fwlayout.h: $(ABI) build/syms.py
	$(call step,GEN,$@) $(PYTHON) build/syms.py $(@D)
$(eval $(call host-test,zpk,../test/zpk.cc shared/zpk/zpk.cc firmware/zpk/load.cc firmware/zpk/hooks.cc firmware/zpk/zpk_hooks.cc firmware/boot/interfaces.cc,$(TEST_FW) -I$(TEST_DIR)/fwlayout,-lz))
$(zpk_test_objs): $(TEST_DIR)/fwlayout/fwlayout.h
