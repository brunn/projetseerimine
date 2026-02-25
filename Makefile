CC = gcc
CFLAGS = -Wall -O2 $(shell pkg-config --cflags sdl2 libavformat libavcodec libswscale libavutil)
LDFLAGS = $(shell pkg-config --libs sdl2 libavformat libavcodec libswscale libavutil) -lGL -lm
SRCS = main.c mesh.c video.c config.c
OBJS = $(SRCS:.c=.o)
TARGET = projmap

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: clean
