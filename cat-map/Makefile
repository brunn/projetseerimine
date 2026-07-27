CC = gcc
CFLAGS = -Wall -O2 -pthread $(shell pkg-config --cflags sdl2 SDL2_ttf libavformat libavcodec libswscale libavutil)
LDFLAGS = $(shell pkg-config --libs sdl2 SDL2_ttf libavformat libavcodec libswscale libavutil) -lGL -lm -pthread
SRCS = main.c mesh.c video.c config.c catmap.c catmap_render.c catmap_overlay.c catmap_manual.c catmap_screen.c catmap_export.c
OBJS = $(SRCS:.c=.o)
TARGET = cat-map

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: clean
