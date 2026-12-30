sources := asset.cc cc.cc display.cc error.cc metrics.cc monitor.cc panel.cc ir.cc nam.cc nam_json.cc render.cc sd.cc session.cc \
           transfer.cc patch/graph.cc patch/patch.cc

# Hide compiler-emitted symbols even in unoptimized SDK builds.
SDK_MAP := host/libzoib/exports.map
SDK_LINK := -shared -Wl,-z,defs,--gc-sections,--version-script=$(SDK_MAP)
SDK_SRC := $(addprefix host/libzoib/,$(sources)) $(LINK_SRC) $(ZPK_SRC)
SDK_HEADERS := host/records.hh host/libzoib/internal.h host/libzoib/display.h host/libzoib/asset.h host/libzoib/ir.h host/libzoib/nam.h host/libzoib/patch/snapshot.h \
               shared/zint.h shared/zname.h shared/zmod_variant.h shared/zir.h shared/znam_engine.h shared/znam_model.h \
               shared/zpk/metadata.h shared/zpk/zpk.h \
               $(addprefix shared/wire/,metrics.h monitor.h panel.h patchmid.h sdmidi.h zbytes.h zchunk.h zlink.h)
