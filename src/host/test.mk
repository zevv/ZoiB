# Host test runners on greatest: make test builds and runs each one.
# Run one runner with make test/NAME, one test with .obj/host/test/NAME/NAME -t TEST.
# Output goes to .obj/host/test/NAME/NAME.log, shown on failure; verbose=1
# runs each runner with -v and prints its output.
.PHONY: test
TEST_DIR := .obj/host/test
TEST_FLAGS := $(HOST_FLAGS) -Wall -Wextra -Werror -UNDEBUG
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

$(eval $(call host-test,clock,../test/clock.c,-std=c11 -Ihost/libzoib/include,$(TEST_ZOIB)))
$(eval $(call host-test,graph,../test/graph.c host/libzoib/patch/graph.c,-std=c11 -Ihost/libzoib -Ihost/libzoib/include -Ihost/libzoib/patch,))
$(eval $(call host-test,ir,../test/ir.c host/libzoib/ir.c,-std=c11 -Ihost/libzoib -Ihost/libzoib/include,-lm))
$(eval $(call host-test,sd,../test/sd.c,-std=c11 -DZOIB_HOST -Ifirmware/include -Ifirmware/native,))
$(eval $(call host-test,asset,../test/asset.c,-std=c11 -DZOIB_HOST -Ifirmware/include -Ifirmware/lib -Ifirmware/native,))
$(eval $(call host-test,reset,../test/reset.c host/libzoib/session.c host/libzoib/monitor.c shared/wire/zlink.c,-std=c11 -DZOIB_HOST -Ifirmware/include -Ifirmware/native -Ihost/libzoib/include -Ihost/libzoib -ffunction-sections,$(TEST_GC)))
$(eval $(call host-test,iq,../test/iq.c,-std=c11 -DZOIB_HOST -Ifirmware/include -Ifirmware/native,$(TEST_ZHOST) -lm))
$(eval $(call host-test,conv,../test/conv.c ../test/conv-cache.c,-std=c11 -DZOIB_HOST -Ifirmware/include -Ifirmware/lib -Ifirmware/native -Ifirmware/packages/module/conv,-lm,../test/conv.c:-fsanitize=thread))
$(eval $(call host-test,display,../test/display.c host/libzoib/panel.c host/libzoib/display.c host/libzoib/render.c host/zoib/display.c host/zoib/render.c,-std=c11 -DZOIB_HOST -Ifirmware/include -Ihost/libzoib -Ihost/libzoib/include,))
