#include "video.h"
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
#include <stdlib.h>

struct VideoPlayer {
    AVFormatContext *fmt;
    AVCodecContext  *dec;
    struct SwsContext *sws;
    AVFrame  *frame, *rgb;
    AVPacket *pkt;
    int       stream;
    int       w, h;
    uint8_t  *data;
    double    fps;
};

VideoPlayer *video_open(const char *path)
{
    VideoPlayer *vp = calloc(1, sizeof(*vp));
    if (!vp) return NULL;

    if (avformat_open_input(&vp->fmt, path, NULL, NULL) < 0) goto fail;
    if (avformat_find_stream_info(vp->fmt, NULL) < 0) goto fail;

    const AVCodec *codec = NULL;
    vp->stream = av_find_best_stream(vp->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (vp->stream < 0) goto fail;

    vp->dec = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(vp->dec, vp->fmt->streams[vp->stream]->codecpar);
    if (avcodec_open2(vp->dec, codec, NULL) < 0) goto fail;

    vp->w = vp->dec->width;
    vp->h = vp->dec->height;
    vp->fps = av_q2d(vp->fmt->streams[vp->stream]->avg_frame_rate);
    if (vp->fps <= 0) vp->fps = 25.0;

    vp->sws = sws_getContext(vp->w, vp->h, vp->dec->pix_fmt,
                             vp->w, vp->h, AV_PIX_FMT_RGB24,
                             SWS_BILINEAR, NULL, NULL, NULL);
    if (!vp->sws) goto fail;

    vp->frame = av_frame_alloc();
    vp->rgb   = av_frame_alloc();
    vp->pkt   = av_packet_alloc();

    int size = av_image_get_buffer_size(AV_PIX_FMT_RGB24, vp->w, vp->h, 1);
    vp->data = malloc(size + 128);  /* extra padding for SIMD overrun */
    av_image_fill_arrays(vp->rgb->data, vp->rgb->linesize, vp->data,
                         AV_PIX_FMT_RGB24, vp->w, vp->h, 1);
    return vp;
fail:
    video_close(vp);
    return NULL;
}

int video_decode_frame(VideoPlayer *vp)
{
    for (int tries = 0; tries < 4096; tries++) {
        int ret = avcodec_receive_frame(vp->dec, vp->frame);
        if (ret == 0) {
            sws_scale(vp->sws, (const uint8_t *const *)vp->frame->data,
                      vp->frame->linesize, 0, vp->h,
                      vp->rgb->data, vp->rgb->linesize);
            return 1;
        }
        if (ret == AVERROR_EOF) return 0;

        ret = av_read_frame(vp->fmt, vp->pkt);
        if (ret < 0) {
            avcodec_send_packet(vp->dec, NULL);
            continue;
        }
        if (vp->pkt->stream_index == vp->stream)
            avcodec_send_packet(vp->dec, vp->pkt);
        av_packet_unref(vp->pkt);
    }
    return 0;
}

uint8_t *video_rgb_data(VideoPlayer *vp) { return vp->data; }
int video_width(VideoPlayer *vp)  { return vp->w; }
int video_height(VideoPlayer *vp) { return vp->h; }
double video_fps(VideoPlayer *vp) { return vp->fps; }

void video_rewind(VideoPlayer *vp)
{
    av_seek_frame(vp->fmt, vp->stream, 0, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(vp->dec);
}

void video_close(VideoPlayer *vp)
{
    if (!vp) return;
    free(vp->data);
    if (vp->pkt)   av_packet_free(&vp->pkt);
    if (vp->rgb)   av_frame_free(&vp->rgb);
    if (vp->frame) av_frame_free(&vp->frame);
    if (vp->sws)   sws_freeContext(vp->sws);
    if (vp->dec)   avcodec_free_context(&vp->dec);
    if (vp->fmt)   avformat_close_input(&vp->fmt);
    free(vp);
}
