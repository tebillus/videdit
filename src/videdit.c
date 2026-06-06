/* core.c
 * Heavy engine functions: FFmpeg decoding
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/mathematics.h>
#include <libavutil/samplefmt.h>
#include <libavutil/channel_layout.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>

#include "videdit.h"

#define TARGET_FPS 24.0
#define TARGET_PIX_FMT AV_PIX_FMT_RGBA

/* Function: decoder_load_clip
 * Purpose: Open file, build 24fps frame map, extract and resample audio
 * Parameters: path, out_clip, requested_width, requested_height
 * Returns: ERR_OK or negative error code
 */
int decoder_load_clip(const char *path, clip_t *out_clip,
                      int requested_width, int requested_height)
{
    AVFormatContext *fmt_ctx = NULL;
    int err = avformat_open_input(&fmt_ctx, path, NULL, NULL);
    if (err < 0) {
        fprintf(stderr, "decoder: cannot open input %s\n", path);
        return ERR_DECODE;
    }
    err = avformat_find_stream_info(fmt_ctx, NULL);
    if (err < 0) {
        avformat_close_input(&fmt_ctx);
        return ERR_DECODE;
    }

    int video_stream = -1;
    int audio_stream = -1;
    for (unsigned int i = 0; i < fmt_ctx->nb_streams; i++) {
        AVStream *st = fmt_ctx->streams[i];
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && video_stream < 0) {
            video_stream = (int) i;
        }
        if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && audio_stream < 0) {
            audio_stream = (int) i;
        }
    }

    /* --- Video Decoding & 24fps Conversion --- */
    if (video_stream >= 0 && requested_width > 0 && requested_height > 0) {
        AVStream *vst = fmt_ctx->streams[video_stream];
        const AVCodec *vcodec = avcodec_find_decoder(vst->codecpar->codec_id);
        AVCodecContext *vctx = avcodec_alloc_context3(vcodec);
        avcodec_parameters_to_context(vctx, vst->codecpar);
        avcodec_open2(vctx, vcodec, NULL);

        /* Allocate RGBA conversion frame */
        AVFrame *rgba_frame = av_frame_alloc();
        rgba_frame->format = TARGET_PIX_FMT;
        rgba_frame->width  = requested_width;
        rgba_frame->height = requested_height;
        av_frame_get_buffer(rgba_frame, 0);

        struct SwsContext *sws = sws_getContext(
            vctx->width, vctx->height, vctx->pix_fmt,
            requested_width, requested_height, TARGET_PIX_FMT,
            SWS_BILINEAR, NULL, NULL, NULL);

        /* Total duration in seconds */
        double duration = 0.0;
        if (vst->duration > 0 && vst->time_base.den > 0) {
            duration = av_q2d(vst->time_base) * (double) vst->duration;
        } else if (fmt_ctx->duration > 0) {
            duration = (double) fmt_ctx->duration / AV_TIME_BASE;
        }
        if (duration <= 0) {
            duration = 10.0; /* fallback */
        }
        out_clip->duration = duration;

        uint32_t target_frames = (uint32_t) (duration * TARGET_FPS);
        if (target_frames < 1) {
            target_frames = 1;
        }
        out_clip->frame_count = target_frames;

        /* Allocate lazy frame cache metadata */
        typedef struct {
            double pts_sec;
            bool   decoded;
        } frame_meta_t;
        frame_meta_t *meta = calloc(target_frames, sizeof(frame_meta_t));
        for (uint32_t i = 0; i < target_frames; ++i) {
            meta[i].pts_sec = i / TARGET_FPS;
            meta[i].decoded = false;
        }

        /* Decode all source frames, assign to nearest target slot */
        AVPacket *pkt = av_packet_alloc();
        AVFrame *frame = av_frame_alloc();
        while (av_read_frame(fmt_ctx, pkt) >= 0) {
            if (pkt->stream_index != video_stream) {
                av_packet_unref(pkt);
                continue;
            }
            avcodec_send_packet(vctx, pkt);
            int ret;
            while ((ret = avcodec_receive_frame(vctx, frame)) == 0) {
                double pts_sec = av_q2d(vst->time_base) * (double) frame->pts;
                /* Find nearest target frame not yet filled */
                uint32_t target_idx = (uint32_t) (pts_sec * TARGET_FPS + 0.5);
                if (target_idx >= target_frames) {
                    target_idx = target_frames - 1;
                }
                meta[target_idx].pts_sec = pts_sec;
                meta[target_idx].decoded = true;
                /* Cache all decoded frames in a flat array */
                if (out_clip->frame_cache == NULL) {
                    size_t buf_size = (size_t) requested_width * requested_height * 4;
                    out_clip->frame_cache = malloc(buf_size * target_frames);
                }
                sws_scale(sws, (const uint8_t *const *) frame->data,
                          frame->linesize, 0, vctx->height,
                          rgba_frame->data, rgba_frame->linesize);
                size_t row_size = (size_t) requested_width * 4;
                uint8_t *dst = (uint8_t *) out_clip->frame_cache
                               + (size_t) target_idx * row_size * requested_height;
                for (int y = 0; y < requested_height; ++y) {
                    memcpy(dst + y * row_size,
                           rgba_frame->data[0] + y * rgba_frame->linesize[0],
                           row_size);
                }
            }
            av_packet_unref(pkt);
        }
        /* Hold-frame fill: propagate last decoded frame forward */
        bool have_prev = false;
        for (uint32_t i = 0; i < target_frames; ++i) {
            if (meta[i].decoded) {
                have_prev = true;
            } else if (have_prev && i > 0) {
                size_t row_size = (size_t) requested_width * 4;
                size_t frame_size = row_size * requested_height;
                uint8_t *dst = (uint8_t *) out_clip->frame_cache + i * frame_size;
                uint8_t *src = dst - frame_size;
                memcpy(dst, src, frame_size);
            }
        }

        free(meta);
        av_packet_free(&pkt);
        av_frame_free(&frame);
        av_frame_free(&rgba_frame);
        sws_freeContext(sws);
        avcodec_free_context(&vctx);
        out_clip->has_video = true;
    }

    /* --- Audio Decoding & Resampling --- */
    if (audio_stream >= 0) {
        AVStream *ast = fmt_ctx->streams[audio_stream];
        const AVCodec *acodec = avcodec_find_decoder(ast->codecpar->codec_id);
        AVCodecContext *actx = avcodec_alloc_context3(acodec);
        avcodec_parameters_to_context(actx, ast->codecpar);
        avcodec_open2(actx, acodec, NULL);

        SwrContext *swr = swr_alloc();
        av_opt_set_chlayout(swr, "in_chlayout", &actx->ch_layout, 0);
        av_opt_set_int(swr, "in_sample_rate", actx->sample_rate, 0);
        av_opt_set_sample_fmt(swr, "in_sample_fmt", actx->sample_fmt, 0);
        AVChannelLayout out_chlayout;
        av_channel_layout_default(&out_chlayout, AUDIO_CHANNELS);
        av_opt_set_chlayout(swr, "out_chlayout", &out_chlayout, 0);
        av_opt_set_int(swr, "out_sample_rate", AUDIO_SAMPLE_RATE, 0);
        av_opt_set_sample_fmt(swr, "out_sample_fmt", AV_SAMPLE_FMT_FLT, 0);
        swr_init(swr);
        av_channel_layout_uninit(&out_chlayout);

        /* Decode all audio */
        AVPacket *pkt = av_packet_alloc();
        AVFrame *frame = av_frame_alloc();
        const size_t chunk = 4096;
        size_t buf_cap = chunk;
        out_clip->audio_samples = malloc(buf_cap * sizeof(float));
        size_t sample_count = 0;

        /* Rewind if we read past start */
        av_seek_frame(fmt_ctx, audio_stream, 0, AVSEEK_FLAG_BACKWARD);

        while (av_read_frame(fmt_ctx, pkt) >= 0) {
            if (pkt->stream_index != audio_stream) {
                av_packet_unref(pkt);
                continue;
            }
            avcodec_send_packet(actx, pkt);
            int ret;
            while ((ret = avcodec_receive_frame(actx, frame)) == 0) {
                int out_samples = swr_get_out_samples(swr, frame->nb_samples);
                size_t need = (size_t) out_samples * AUDIO_CHANNELS;
                if (sample_count + need > buf_cap) {
                    while (buf_cap < sample_count + need) {
                        buf_cap += chunk;
                    }
                    out_clip->audio_samples = realloc(out_clip->audio_samples,
                                                      buf_cap * sizeof(float));
                }
                float *out_ptr = out_clip->audio_samples + sample_count;
                int got = swr_convert(swr, (uint8_t **) &out_ptr, out_samples,
                                      (const uint8_t **) frame->data,
                                      frame->nb_samples);
                sample_count += (size_t) got * AUDIO_CHANNELS;
            }
            av_packet_unref(pkt);
        }
        out_clip->audio_sample_count = (uint32_t) sample_count;
        av_packet_free(&pkt);
        av_frame_free(&frame);
        swr_free(&swr);
        avcodec_free_context(&actx);
        out_clip->has_audio = true;
    }

    avformat_close_input(&fmt_ctx);
    return ERR_OK;
}
