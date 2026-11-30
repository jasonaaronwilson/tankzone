CC = clang
VERSION := $(shell cat VERSION)
CFLAGS = -Wall -Wextra -Werror -O2 -std=c11 -MMD -MP -DTANKZONE_VERSION=$(VERSION) $(shell pkg-config --cflags sdl2)
LDFLAGS = $(shell pkg-config --libs sdl2) -lm

SRCS = src/main.c src/math3d.c src/vector_font.c src/world.c src/game.c
OBJS = $(SRCS:.c=.o)
DEPS = $(SRCS:.c=.d)
TARGET = tankzone

.PHONY: all web clean run

all: $(TARGET)

web: docs/tankzone.js

docs/tankzone.js: $(SRCS) VERSION
	mkdir -p docs /tmp/emcache
	@if [ ! -f /tmp/emcache/sysroot_install.stamp ] && [ -d /usr/share/emscripten/cache ]; then \
		cp -rn /usr/share/emscripten/cache/* /tmp/emcache/; \
	fi
	EM_CACHE=/tmp/emcache EM_FROZEN_CACHE=0 emcc $(SRCS) -Wall -Wextra -Werror -O2 -std=c11 -DTANKZONE_VERSION=$(VERSION) \
		-sUSE_SDL=2 -sALLOW_MEMORY_GROWTH=1 -lm -o $@

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

src/%.o: src/%.c
	$(CC) $(CFLAGS) -c -o $@ $<

src/main.o: VERSION

-include $(DEPS)

clean:
	rm -f $(OBJS) $(DEPS) $(TARGET)

run: $(TARGET)
	./$(TARGET)
