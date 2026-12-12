CROSS_COMPILE ?= $(shell ls /opt/*/bin/*-gcc 2>/dev/null | head -n1 | sed 's/gcc$$//')
CC      = $(CROSS_COMPILE)gcc
STRIP   = $(CROSS_COMPILE)strip
SYSROOT ?= $(shell $(CC) -print-sysroot)
HOST_CC ?= gcc

CFLAGS  = -std=gnu99 -O2 -Wall -Wextra -Wno-unused-parameter -pthread -D_REENTRANT \
          -I$(SYSROOT)/usr/include/SDL2 $(EXTRA_CFLAGS)

UI_OBJS     = src/main.c src/platform.c src/ui_gfx.c src/audio_ctrl.c src/preview_audio.c src/eq_dsp.c src/cJSON.c
UI_LIBS     = -lSDL2_ttf -lSDL2 -lm -lpthread

DAEMON_OBJS = src/daemon.c src/eq_dsp.c src/cJSON.c
PLUGIN_OBJS = src/pcm_usbeq.c src/eq_dsp.c src/cJSON.c
ALSA_LIBS   = -lasound -lm -lpthread -ldl $(EXTRA_ALSA_LIBS)

.PHONY: all clean

all: usbaudio_ui usbaudio_daemon libasound_module_pcm_usbeq.so

usbaudio_ui: $(UI_OBJS)
	$(CC) $(CFLAGS) $(UI_OBJS) -o $@ $(LDFLAGS) $(UI_LIBS)
	$(STRIP) $@

usbaudio_daemon: $(DAEMON_OBJS)
	$(CC) $(CFLAGS) $(DAEMON_OBJS) -o $@ $(LDFLAGS) $(ALSA_LIBS)
	$(STRIP) $@

libasound_module_pcm_usbeq.so: $(PLUGIN_OBJS)
	$(CC) $(CFLAGS) -fPIC -DPIC -shared -Wl,-soname,libasound_module_pcm_usbeq.so \
		$(PLUGIN_OBJS) -o $@ $(LDFLAGS) $(ALSA_LIBS)
	$(STRIP) --strip-unneeded $@

test_eq: src/test_eq.c src/eq_dsp.c src/cJSON.c src/eq_common.h src/cJSON.h
	$(HOST_CC) -std=c99 -O2 -Wall -Wextra -Wno-unused-parameter \
		src/test_eq.c src/eq_dsp.c src/cJSON.c -o $@ -lm

clean:
	rm -f usbaudio_ui usbaudio_daemon libasound_module_pcm_usbeq.so test_eq
