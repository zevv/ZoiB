PATCH_SRC := host/libzoibpatch/catalog.cc host/libzoibpatch/model.cc
PATCH_HEADERS := host/libzoibpatch/catalog.hh shared/zpatchmeta.h shared/zpatchoptions.h
PATCH_LINK = -shared -Wl,-z,defs,-z,now,--version-script=host/libzoibpatch/exports.map -Wl,-rpath,'$$ORIGIN'
