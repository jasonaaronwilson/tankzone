CC = clang
VERSION := $(shell cat VERSION)
CFLAGS = -Wall -Wextra -Werror -O2 -std=c11 -MMD -MP -DTANKZONE_VERSION=$(VERSION) $(shell pkg-config --cflags sdl2)
LDFLAGS = $(shell pkg-config --libs sdl2) -lm

SRCS = src/main.c src/math3d.c src/vector_font.c src/world.c src/game.c
OBJS = $(SRCS:.c=.o)
DEPS = $(SRCS:.c=.d)
TARGET = tankzone

.PHONY: all clean run

all: $(TARGET)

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
