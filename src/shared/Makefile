# Used by both the Blackfin firmware and the Linux SDK.
# Like C, allow partial designated initializers. Link with the C driver.
# GCC 15 otherwise injects a libstdc++ assertion handler at -O0.
CXX_MODE := -std=c++20 -fno-exceptions -fno-rtti -fno-threadsafe-statics \
            -Wno-missing-field-initializers -D_GLIBCXX_NO_ASSERTIONS
LINK_SRC := shared/wire/zlink.cc
ZPK_SRC := shared/zpk/zpk.cc
