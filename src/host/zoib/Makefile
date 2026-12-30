common := main.cc commands.cc usage.cc asset.cc $(filter-out cmd_live.cc,$(notdir $(wildcard host/zoib/cmd_*.cc))) \
          device.cc result.cc files.cc stream.cc graph.cc session.cc display.cc render.cc meter.cc catalog.cc \
          help.cc
CLI_SRC := $(addprefix host/zoib/,$(common) cmd_live.cc linux/posix.cc linux/jack_api.cc linux/jack.cc \
           linux/audio.cc linux/capture/capture.cc)
WIN_SRC := $(addprefix host/zoib/,$(common) windows/platform.cc windows/input.cc windows/winmm.cc)
