# Linux -> standalone Windows x64 CLI. The module catalogue is generated
# natively, but neither the native DSP runner nor JACK is linked into the PE.
.PHONY: windows test-windows
override WIN_CLI := ../out/zoib.exe
WIN_CROSS ?= x86_64-w64-mingw32-
# https://zlib.net/fossils/zlib-1.4.tar.gz (SHA-256 below), GCC 15-win32
# 02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584
# x86_64-w64-mingw32-gcc -O2 -c adler32.c compress.c crc32.c deflate.c inffast.c inflate.c inftrees.c trees.c uncompr.c zutil.c
# x86_64-w64-mingw32-ar rcsD libz.a *.o
WIN_ZLIB := host/zoib/windows/libz.a
WIN_CC := $(WIN_CROSS)gcc
WIN_BUILD := .obj/host/windows
WIN_FLAGS := -O2 -Wall -Wextra -Werror -Ishared -Ihost/libzoib/include -Ihost/libzoib \
             $(CLI_INCLUDES) -Ihost/zoib/windows
WIN_LINK := -static -s -Wl,--no-insert-timestamp -lwinmm

$(eval $(call host-group,windows,$(WIN_SRC) $(PATCH_SRC) $(SDK_SRC),$(WIN_FLAGS) $(PATCH_INCLUDES),$(WIN_LINK)))
$(WIN_BUILD)/config $(windows_objs): private override HOSTCC := $(WIN_CC)
$(WIN_BUILD)/config $(windows_objs): private override HOSTCXX := $(WIN_CROSS)g++
$(WIN_BUILD)/config: private override HOSTLDFLAGS :=
$(windows_objs): host/windows.mk
$(WIN_BUILD)/host/libzoibpatch/catalog.o: $(NATIVE)/native.inc
-include $(windows_objs:.o=.d)

$(WIN_CLI): $(windows_objs) $(WIN_ZLIB)
	mkdir -p $(@D)
	$(call step,WINLD) $(WIN_CC) $^ $(WIN_LINK) -o $@

windows: $(WIN_CLI)
	$(call step,CHECK,$<) LC_ALL=C $(WIN_CROSS)objdump -p $< > $(WIN_BUILD)/imports
	awk '/file format pei-x86-64/ { x64=1 } /DLL Name:/ { dll=tolower($$3); \
	    if (dll=="winmm.dll") winmm=1; else if (dll!="kernel32.dll" && dll!="msvcrt.dll") \
	    { print "Unexpected DLL: " $$3; bad=1 } } END { exit bad || !x64 || !winmm }' $(WIN_BUILD)/imports >&2

$(WIN_BUILD)/winmm-test.exe: ../test/winmm.cc $(WIN_BUILD)/config host/windows.mk \
        $(WIN_BUILD)/host/zoib/windows/input.o $(WIN_BUILD)/host/zoib/windows/platform.o \
        $(WIN_BUILD)/host/zoib/stream.o
	$(call step,WINCXX,$<) $(WIN_CROSS)g++ $(CXX_MODE) $(WIN_FLAGS) -MMD -MP -MF $@.d -c $< -o $@.o
	$(call step,WINLD) $(WIN_CC) $@.o $(filter %.o,$^) $(WIN_LINK) -o $@
-include $(WIN_BUILD)/winmm-test.exe.d

test-windows: windows $(WIN_BUILD)/winmm-test.exe
	$(call step,TEST,windows) $(PYTHON) ../test/windows.py $(WIN_CLI) $(WIN_BUILD)/winmm-test.exe
