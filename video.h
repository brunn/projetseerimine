#ifndef VIDEO_H
#define VIDEO_H

#include <stdint.h>

typedef struct VideoPlayer VideoPlayer;

VideoPlayer *video_open(const char *path);
int          video_decode_frame(VideoPlayer *vp);
int          video_skip_frames(VideoPlayer *vp, int count);
uint8_t     *video_rgb_data(VideoPlayer *vp);
int          video_width(VideoPlayer *vp);
int          video_height(VideoPlayer *vp);
double       video_fps(VideoPlayer *vp);
void         video_rewind(VideoPlayer *vp);
void         video_close(VideoPlayer *vp);

#endif
