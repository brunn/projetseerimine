#ifndef VIDEO_H
#define VIDEO_H

#include <stdint.h>

typedef struct VideoPlayer VideoPlayer;

VideoPlayer *video_open(const char *path);
int          video_take_frame(VideoPlayer *vp, uint8_t **out_data);
uint8_t     *video_rgb_data(VideoPlayer *vp);
int          video_width(VideoPlayer *vp);
int          video_height(VideoPlayer *vp);
double       video_fps(VideoPlayer *vp);
void         video_set_paused(VideoPlayer *vp, int paused);
void         video_close(VideoPlayer *vp);

#endif
