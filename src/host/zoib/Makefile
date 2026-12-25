common := main.c commands.c usage.c $(filter-out cmd_live.c,$(notdir $(wildcard host/zoib/cmd_*.c))) \
          device.c result.c files.c stream.c graph.c session.c display.c render.c meter.c catalog.c \
          help.c nam.c nam_json.c
CLI_SRC := $(addprefix host/zoib/,$(common) cmd_live.c linux/posix.c linux/jack_api.c linux/jack.c \
           linux/audio.c linux/capture/capture.c)
WIN_SRC := $(addprefix host/zoib/,$(common) windows/platform.c windows/input.c windows/winmm.c)
