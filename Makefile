CC = clang
CFLAGS = -Wall -Wextra -Werror -O2 -std=c11 $(shell pkg-config --cflags sdl2)
LDFLAGS = $(shell pkg-config --libs sdl2) -lm

SRCS = src/main.c src/math3d.c src/vector_font.c src/world.c src/game.c
OBJS = $(SRCS:.c=.o)
TARGET = tankzone

.PHONY: all clean run

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

src/%.o: src/%.c
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJS) $(TARGET)

run: $(TARGET)
	./$(TARGET)
