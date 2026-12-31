# Standalone source SDK. The archive retains the project's source manifests.
include shared/Makefile
include host/libzoib/Makefile
include host/libzoibpatch/Makefile

CFLAGS ?= -O2 -Wall -Wextra -Werror
CXXFLAGS ?= $(CFLAGS)
flags := -Iinclude -Ihost/libzoib -Ishared -fvisibility=hidden -ffunction-sections -fPIC
objects := $(addprefix .obj/,$(addsuffix .o,$(SDK_SRC)))
patch := $(addprefix .obj/,$(addsuffix .o,$(PATCH_SRC)))
.DELETE_ON_ERROR:
.PHONY: all
all: lib/libzoib.so lib/libzoibpatch.so

lib/libzoib.so: $(objects) $(SDK_MAP)
	mkdir -p $(@D)
	$(CC) $(SDK_LINK) $(objects) $(LDFLAGS) -lz -lm -o $@

lib/libzoibpatch.so: $(patch) lib/libzoib.so host/libzoibpatch/exports.map
	$(CC) $(PATCH_LINK) $(patch) $(LDFLAGS) -Llib -lzoib -lm -o $@

$(patch): $(PATCH_HEADERS) include/zoibpatch.h include/zoibpatch_group.h \
          host/libzoibpatch/stock.inc host/libzoibpatch/custom.inc
$(objects) $(patch): $(SDK_HEADERS) include/zoib.h include/zoib_result.h $(MAKEFILE_LIST)
.obj/%.cc.o: %.cc
	mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(CXX_MODE) $(flags) -fvisibility-inlines-hidden -c $< -o $@

.PHONY: clean
clean:
	rm -f lib/libzoib.so lib/libzoibpatch.so $(objects) $(patch)
