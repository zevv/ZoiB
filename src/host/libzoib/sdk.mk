# Standalone source SDK. The archive retains the project's source manifests.
include shared/Makefile
include host/libzoib/Makefile

CFLAGS ?= -O2 -Wall -Wextra -Werror
CXXFLAGS ?= $(CFLAGS)
flags := -Iinclude -Ihost/libzoib -Ishared -fvisibility=hidden -ffunction-sections -fPIC
objects := $(addprefix .obj/,$(addsuffix .o,$(SDK_SRC)))
.DELETE_ON_ERROR:

lib/libzoib.so: $(objects) $(SDK_MAP)
	mkdir -p $(@D)
	$(CC) $(SDK_LINK) $(objects) $(LDFLAGS) -lz -lm -o $@

$(objects): $(SDK_HEADERS) include/zoib.h include/zoib_result.h $(MAKEFILE_LIST)
.obj/%.cc.o: %.cc
	mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(CXX_MODE) $(flags) -fvisibility-inlines-hidden -c $< -o $@

.PHONY: clean
clean:
	rm -f lib/libzoib.so $(objects)
