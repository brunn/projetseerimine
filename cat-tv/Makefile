CC = gcc
CFLAGS = -Wall -O2 -pthread $(shell pkg-config --cflags sdl2 SDL2_ttf libavformat libavcodec libswscale libavutil)
LDFLAGS = $(shell pkg-config --libs sdl2 SDL2_ttf libavformat libavcodec libswscale libavutil) -lGL -lm -pthread
SRCS = main.c cattv.c video.c catmap_render.c catmap_overlay.c catmap_screen.c
OBJS = $(SRCS:.c=.o)
TARGET = cat-tv

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: clean
