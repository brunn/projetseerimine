#define _POSIX_C_SOURCE 199309L
#include "video.h"
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

#define MAX_DECODE_W 1920
#define MAX_DECODE_H 1080
#define RING 3

struct VideoPlayer {
    AVFormatContext *fmt;
    AVCodecContext  *dec;
    struct SwsContext *sws;
    AVFrame  *frame;
    AVPacket *pkt;
    int       stream;
    int       src_w, src_h;
    int       w, h;
    double    fps;
    size_t    frame_bytes;

    uint8_t  *buf[RING];

    /* producer writes buf[head%RING], advances head.
       consumer holds buf[tail%RING] between take calls.
       invariants: head monotonic, tail <= head, head - tail < RING. */
    atomic_uint head;
    atomic_uint tail;
    unsigned    last_taken;     /* consumer-local */

    atomic_int  paused;
    atomic_int  stop;
    pthread_t   thr;
    int         thread_started;
};

static int pull_one(VideoPlayer *vp)
{
    for (int tries = 0; tries < 4096; tries++) {
        int ret = avcodec_receive_frame(vp->dec, vp->frame);
        if (ret == 0) return 1;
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

static void decode_to_rgb(VideoPlayer *vp, uint8_t *dst)
{
    uint8_t *dst_data[4] = { dst, NULL, NULL, NULL };
    int      dst_ls[4]   = { vp->w * 3, 0, 0, 0 };
    sws_scale(vp->sws, (const uint8_t *const *)vp->frame->data,
              vp->frame->linesize, 0, vp->src_h,
              dst_data, dst_ls);
    av_frame_unref(vp->frame);
}

static void ns_sleep(long ns)
{
    struct timespec ts = { ns / 1000000000L, ns % 1000000000L };
    nanosleep(&ts, NULL);
}

static long long ns_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void *worker(void *arg)
{
    VideoPlayer *vp = arg;
    double    frame_ns = 1e9 / vp->fps;
    long long t0 = ns_now();
    long long n  = 1;   /* slot 0 prime'itud enne thread'i käivitust */

    while (!atomic_load_explicit(&vp->stop, memory_order_relaxed)) {
        if (atomic_load_explicit(&vp->paused, memory_order_relaxed)) {
            ns_sleep(10000000L);
            t0 = ns_now();
            n = 0;
            continue;
        }

        if (!pull_one(vp)) {
            av_seek_frame(vp->fmt, vp->stream, 0, AVSEEK_FLAG_BACKWARD);
            avcodec_flush_buffers(vp->dec);
            t0 = ns_now();
            n = 0;
            continue;
        }

        /* oota kuni ringis on ruumi (consumer hoiab tail-slotti) */
        unsigned h = atomic_load_explicit(&vp->head, memory_order_relaxed);
        while (h - atomic_load_explicit(&vp->tail, memory_order_acquire) >= RING) {
            if (atomic_load_explicit(&vp->stop, memory_order_relaxed)) {
                av_frame_unref(vp->frame);
                return NULL;
            }
            ns_sleep(1000000L);
        }

        decode_to_rgb(vp, vp->buf[h % RING]);
        atomic_store_explicit(&vp->head, h + 1, memory_order_release);

        /* paceing t0-st: hoiab vältida kuhjuvat drifti */
        long long target = t0 + (long long)((double)n * frame_ns);
        long long now    = ns_now();
        long long wait   = target - now;
        if (wait > 0) ns_sleep(wait);
        else if (wait < -(long long)(frame_ns * 4)) {
            t0 = now;
            n  = 0;
        }
        n++;
    }
    return NULL;
}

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
    vp->dec->thread_count = 2;
    if (avcodec_open2(vp->dec, codec, NULL) < 0) goto fail;

    vp->src_w = vp->dec->width;
    vp->src_h = vp->dec->height;
    vp->fps = av_q2d(vp->fmt->streams[vp->stream]->avg_frame_rate);
    if (vp->fps <= 0) vp->fps = 25.0;

    vp->w = vp->src_w;
    vp->h = vp->src_h;
    if (vp->w > MAX_DECODE_W || vp->h > MAX_DECODE_H) {
        double scale = 1.0;
        if (vp->w > MAX_DECODE_W)
            scale = (double)MAX_DECODE_W / vp->w;
        if (vp->h * scale > MAX_DECODE_H)
            scale = (double)MAX_DECODE_H / vp->h;
        vp->w = (int)(vp->src_w * scale) & ~1;
        vp->h = (int)(vp->src_h * scale) & ~1;
        if (vp->w < 2) vp->w = 2;
        if (vp->h < 2) vp->h = 2;
    }

    vp->sws = sws_getContext(vp->src_w, vp->src_h, vp->dec->pix_fmt,
                             vp->w, vp->h, AV_PIX_FMT_RGB24,
                             SWS_BILINEAR, NULL, NULL, NULL);
    if (!vp->sws) goto fail;

    vp->frame = av_frame_alloc();
    vp->pkt   = av_packet_alloc();
    if (!vp->frame || !vp->pkt) goto fail;

    vp->frame_bytes = (size_t)vp->w * vp->h * 3;
    for (int i = 0; i < RING; i++) {
        vp->buf[i] = malloc(vp->frame_bytes + 128);  /* extra padding SIMD jaoks */
        if (!vp->buf[i]) goto fail;
    }

    /* prime esimene kaader slotti 0 sünkroonselt */
    if (!pull_one(vp)) goto fail;
    decode_to_rgb(vp, vp->buf[0]);

    atomic_init(&vp->head, 1u);
    atomic_init(&vp->tail, 0u);
    atomic_init(&vp->paused, 0);
    atomic_init(&vp->stop, 0);
    vp->last_taken = 0;

    if (vp->w != vp->src_w || vp->h != vp->src_h)
        printf("  skaleeritud %dx%d -> %dx%d\n", vp->src_w, vp->src_h, vp->w, vp->h);

    if (pthread_create(&vp->thr, NULL, worker, vp) != 0) goto fail;
    vp->thread_started = 1;
    return vp;

fail:
    video_close(vp);
    return NULL;
}

int video_take_frame(VideoPlayer *vp, uint8_t **out_data)
{
    unsigned h = atomic_load_explicit(&vp->head, memory_order_acquire);
    if (h == vp->last_taken) return 0;
    unsigned latest = h - 1;
    atomic_store_explicit(&vp->tail, latest, memory_order_release);
    vp->last_taken = h;
    *out_data = vp->buf[latest % RING];
    return 1;
}

uint8_t *video_rgb_data(VideoPlayer *vp) { return vp->buf[0]; }  /* prime-frame init-tekstuuri jaoks */
int video_width(VideoPlayer *vp)  { return vp->w; }
int video_height(VideoPlayer *vp) { return vp->h; }
double video_fps(VideoPlayer *vp) { return vp->fps; }

void video_set_paused(VideoPlayer *vp, int paused)
{
    atomic_store_explicit(&vp->paused, paused ? 1 : 0, memory_order_relaxed);
}

void video_close(VideoPlayer *vp)
{
    if (!vp) return;
    if (vp->thread_started) {
        atomic_store_explicit(&vp->stop, 1, memory_order_relaxed);
        pthread_join(vp->thr, NULL);
    }
    for (int i = 0; i < RING; i++) free(vp->buf[i]);
    if (vp->pkt)   av_packet_free(&vp->pkt);
    if (vp->frame) av_frame_free(&vp->frame);
    if (vp->sws)   sws_freeContext(vp->sws);
    if (vp->dec)   avcodec_free_context(&vp->dec);
    if (vp->fmt)   avformat_close_input(&vp->fmt);
    free(vp);
}
