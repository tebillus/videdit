/* videdit.h
 * Unified interface: types, structures, inline helpers, and heavy-function prototypes
 */
#ifndef VIDEDIT_H
#define VIDEDIT_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>

#include <raylib.h>

/* ------------------------------------------------------------------ */
/* Constants                                                            */
/* ------------------------------------------------------------------ */

/* 3 minutes at 24fps */
#define MAX_TIMELINE_FRAMES  (3u * 60u * 24u)

/* 3 minutes at 48kHz stereo float */
#define AUDIO_SAMPLE_RATE    48000
#define AUDIO_CHANNELS       2
#define MAX_AUDIO_SAMPLES    (3u * 60u * AUDIO_SAMPLE_RATE * AUDIO_CHANNELS)

/* Maximum clips and regions */
#define MAX_CLIPS            16
#define MAX_REGIONS          32

/* Frame dimensions for internal buffers */
#define PREVIEW_WIDTH        1280
#define PREVIEW_HEIGHT       720

/* ------------------------------------------------------------------ */
/* Error codes                                                          */
/* ------------------------------------------------------------------ */

enum {
    ERR_OK = 0,
    ERR_NOMEM = -1,
    ERR_NOTFOUND = -2,
    ERR_DECODE = -3,
    ERR_INVALID = -4
};

/* ------------------------------------------------------------------ */
/* Timeline data structures                                             */
/* ------------------------------------------------------------------ */

enum frame_source_kind {
    FRAME_EMPTY = 0,
    FRAME_HOLD  = 1,
    FRAME_CLIP  = 2
};

/* A single video frame slot on the timeline */
typedef struct {
    uint32_t clip_id;      /* index into clips array, 0 if empty */
    uint32_t frame_idx;    /* frame index within the clip's 24fps sequence */
    uint8_t  kind;         /* frame_source_kind */
} video_slot_t;

/* An audio sample segment on the timeline (references clip samples) */
typedef struct {
    uint32_t clip_id;
    uint32_t sample_start; /* first sample in clip buffer */
    uint32_t sample_count;
    uint32_t timeline_start_sample;
} audio_segment_t;

/* Clip properties after loading and 24fps conversion */
typedef struct {
    char path[512];
    double duration;           /* original duration in seconds */
    uint32_t frame_count;      /* number of frames at 24fps */
    float   *audio_samples;    /* interleaved stereo float samples */
    uint32_t audio_sample_count;
    void    *frame_cache;      /* decoded RGB frame data (lazy-loaded by decoder) */
    bool     has_video;
    bool     has_audio;
} clip_t;

/* Timeline holds the 3-minute composition */
typedef struct {
    video_slot_t    video_slots[MAX_TIMELINE_FRAMES];
    audio_segment_t audio_segments[MAX_REGIONS];
    size_t          audio_segment_count;

    clip_t clips[MAX_CLIPS];
    size_t clip_count;

    uint32_t current_frame;
    bool     playing;
    uint32_t playhead_sample; /* current audio playback position */
} timeline_t;

/* ------------------------------------------------------------------ */
/* Editor UI state                                                      */
/* ------------------------------------------------------------------ */

typedef struct {
    int selected_clip;
} editor_ui_state_t;

/* ------------------------------------------------------------------ */
/* Render state                                                         */
/* ------------------------------------------------------------------ */

typedef struct {
    Texture2D video_texture;
    bool      texture_valid;
} render_state_t;

/* ------------------------------------------------------------------ */
/* Inline timeline helpers                                              */
/* ------------------------------------------------------------------ */

/* Function: timeline_init
 * Purpose: Reset timeline to default empty state
 * Parameters: t (timeline pointer)
 * Returns: ERR_OK on success
 */
static inline int timeline_init(timeline_t *t)
{
    memset(t, 0, sizeof(*t));
    for (uint32_t i = 0; i < MAX_TIMELINE_FRAMES; ++i) {
        t->video_slots[i].kind = FRAME_EMPTY;
    }
    t->playing = false;
    t->current_frame = 0;
    t->playhead_sample = 0;
    return ERR_OK;
}

/* Function: timeline_seek
 * Purpose: Move playhead to absolute frame, clamped to valid range
 * Parameters: t, frame
 * Returns: ERR_OK
 */
static inline int timeline_seek(timeline_t *t, uint32_t frame)
{
    if (frame >= MAX_TIMELINE_FRAMES) {
        frame = MAX_TIMELINE_FRAMES - 1;
    }
    t->current_frame = frame;
    t->playhead_sample = (uint64_t) frame * AUDIO_SAMPLE_RATE * AUDIO_CHANNELS / 24;
    return ERR_OK;
}

/* Function: timeline_advance
 * Purpose: Step playhead forward by one frame if playing
 * Parameters: t
 * Returns: ERR_OK, or 1 if end reached
 */
static inline int timeline_advance(timeline_t *t)
{
    if (!t->playing) {
        return ERR_OK;
    }
    if (t->current_frame + 1 >= MAX_TIMELINE_FRAMES) {
        t->playing = false;
        return 1;
    }
    t->current_frame++;
    t->playhead_sample = (uint64_t) t->current_frame * AUDIO_SAMPLE_RATE * AUDIO_CHANNELS / 24;
    return ERR_OK;
}

/* Function: timeline_add_clip
 * Purpose: Register a new clip into the timeline project
 * Parameters: t, path, out_clip_id
 * Returns: ERR_OK or negative error code
 */
static inline int timeline_add_clip(timeline_t *t, const char *path, uint32_t *out_clip_id)
{
    if (t->clip_count >= MAX_CLIPS) {
        return ERR_NOMEM;
    }
    clip_t *c = &t->clips[t->clip_count];
    memset(c, 0, sizeof(*c));
    strncpy(c->path, path, sizeof(c->path) - 1);
    c->path[sizeof(c->path) - 1] = '\0';
    *out_clip_id = (uint32_t) t->clip_count;
    t->clip_count++;
    return ERR_OK;
}

/* Function: timeline_place_video
 * Purpose: Place a clip's video onto the timeline at a given frame offset
 * Parameters: t, clip_id, src_start_frame, src_end_frame, timeline_start
 * Returns: ERR_OK or negative error code
 */
static inline int timeline_place_video(timeline_t *t, uint32_t clip_id,
                                       uint32_t src_start_frame,
                                       uint32_t src_end_frame,
                                       uint32_t timeline_start)
{
    if (clip_id >= t->clip_count) {
        return ERR_INVALID;
    }
    const clip_t *c = &t->clips[clip_id];
    if (src_end_frame > c->frame_count) {
        src_end_frame = c->frame_count;
    }
    uint32_t frames = src_end_frame - src_start_frame;
    if (timeline_start + frames > MAX_TIMELINE_FRAMES) {
        frames = MAX_TIMELINE_FRAMES - timeline_start;
    }
    for (uint32_t i = 0; i < frames; ++i) {
        video_slot_t *slot = &t->video_slots[timeline_start + i];
        slot->clip_id   = clip_id;
        slot->frame_idx = src_start_frame + i;
        slot->kind      = FRAME_CLIP;
    }
    return ERR_OK;
}

/* Function: timeline_place_audio
 * Purpose: Place a clip's audio onto the timeline at a given sample offset
 * Parameters: t, clip_id, src_sample_start, sample_count, timeline_sample_start
 * Returns: ERR_OK or negative error code
 */
static inline int timeline_place_audio(timeline_t *t, uint32_t clip_id,
                                       uint32_t src_sample_start,
                                       uint32_t sample_count,
                                       uint32_t timeline_sample_start)
{
    if (clip_id >= t->clip_count) {
        return ERR_INVALID;
    }
    if (t->audio_segment_count >= MAX_REGIONS) {
        return ERR_NOMEM;
    }
    audio_segment_t *seg = &t->audio_segments[t->audio_segment_count++];
    seg->clip_id = clip_id;
    seg->sample_start = src_sample_start;
    seg->sample_count = sample_count;
    seg->timeline_start_sample = timeline_sample_start;
    return ERR_OK;
}

/* Function: timeline_clear_video
 * Purpose: Clear all video slots in a range
 * Parameters: t, start_frame, end_frame
 * Returns: ERR_OK
 */
static inline int timeline_clear_video(timeline_t *t, uint32_t start_frame,
                                       uint32_t end_frame)
{
    if (end_frame > MAX_TIMELINE_FRAMES) {
        end_frame = MAX_TIMELINE_FRAMES;
    }
    for (uint32_t i = start_frame; i < end_frame; ++i) {
        t->video_slots[i].kind = FRAME_EMPTY;
        t->video_slots[i].clip_id = 0;
        t->video_slots[i].frame_idx = 0;
    }
    return ERR_OK;
}

/* Function: timeline_free
 * Purpose: Release all allocated clip data
 * Parameters: t
 */
static inline void timeline_free(timeline_t *t)
{
    for (size_t i = 0; i < t->clip_count; ++i) {
        clip_t *c = &t->clips[i];
        if (c->audio_samples != NULL) {
            free(c->audio_samples);
            c->audio_samples = NULL;
        }
        if (c->frame_cache != NULL) {
            free(c->frame_cache);
            c->frame_cache = NULL;
        }
    }
    memset(t, 0, sizeof(*t));
}

/* ------------------------------------------------------------------ */
/* Inline decoder helpers                                               */
/* ------------------------------------------------------------------ */

/* Function: decoder_get_frame_rgba
 * Purpose: Read a specific 24fps frame from clip as RGBA buffer
 * Parameters: clip, frame_idx, out_buf (caller provides PREVIEW_W*H*4 bytes)
 * Returns: ERR_OK
 */
static inline int decoder_get_frame_rgba(const clip_t *clip, uint32_t frame_idx,
                                         unsigned char *out_buf)
{
    if (!clip->has_video || clip->frame_cache == NULL) {
        memset(out_buf, 0, (size_t) PREVIEW_WIDTH * PREVIEW_HEIGHT * 4);
        return ERR_NOTFOUND;
    }
    if (frame_idx >= clip->frame_count) {
        frame_idx = clip->frame_count - 1;
    }
    size_t frame_size = (size_t) PREVIEW_WIDTH * PREVIEW_HEIGHT * 4;
    memcpy(out_buf, (uint8_t *) clip->frame_cache + frame_idx * frame_size,
           frame_size);
    return ERR_OK;
}

/* Function: decoder_free_clip
 * Purpose: Release all FFmpeg resources held by a clip
 * Parameters: clip
 */
static inline void decoder_free_clip(clip_t *clip)
{
    if (clip->audio_samples != NULL) {
        free(clip->audio_samples);
        clip->audio_samples = NULL;
    }
    if (clip->frame_cache != NULL) {
        free(clip->frame_cache);
        clip->frame_cache = NULL;
    }
    clip->frame_count = 0;
    clip->audio_sample_count = 0;
    clip->has_video = false;
    clip->has_audio = false;
}

/* ------------------------------------------------------------------ */
/* Inline render helpers                                                */
/* ------------------------------------------------------------------ */

/* Function: render_init
 * Purpose: Initialize raylib window and render state
 * Parameters: state, width, height, title
 * Returns: ERR_OK
 */
static inline int render_init(render_state_t *state, int width, int height,
                              const char *title)
{
    memset(state, 0, sizeof(*state));
    InitWindow(width, height, title);
    SetTargetFPS(60);
    return ERR_OK;
}

/* Function: render_upload_frame
 * Purpose: Upload RGBA buffer to GPU texture for display
 * Parameters: state, rgba_buf, width, height
 * Returns: ERR_OK
 */
static inline int render_upload_frame(render_state_t *state,
                                      const unsigned char *rgba_buf,
                                      int width, int height)
{
    if (state->texture_valid) {
        UnloadTexture(state->video_texture);
    }
    Image img = {
        .data    = (void *) rgba_buf,
        .width   = width,
        .height  = height,
        .format  = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
        .mipmaps = 1
    };
    state->video_texture = LoadTextureFromImage(img);
    state->texture_valid = true;
    return ERR_OK;
}

/* Function: render_destroy
 * Purpose: Close raylib and free GPU resources
 * Parameters: state
 */
static inline void render_destroy(render_state_t *state)
{
    if (state->texture_valid) {
        UnloadTexture(state->video_texture);
        state->texture_valid = false;
    }
    CloseWindow();
}

/* ------------------------------------------------------------------ */
/* Inline editor helpers                                                */
/* ------------------------------------------------------------------ */

/* Function: editor_init_ui
 * Purpose: Reset editor UI state
 * Parameters: ui
 */
static inline void editor_init_ui(editor_ui_state_t *ui)
{
    memset(ui, 0, sizeof(*ui));
    ui->selected_clip = -1;
}

/* ------------------------------------------------------------------ */
/* Heavy-function prototypes (defined in videdit.c et main.c)         */
/* ------------------------------------------------------------------ */

/* Function: decoder_load_clip
 * Purpose: Open file, build 24fps frame map, extract and resample audio
 * Parameters: path, out_clip, requested_width, requested_height
 * Returns: ERR_OK or negative error code
 
int decoder_load_clip(const char *path, clip_t *out_clip,
                      int requested_width, int requested_height);

 * Function: editor_run
 * Purpose: Enter editing mode until user exits or switches
 * Parameters: tl, rs, ui
 * Returns: 0 when user requests mode switch, negative on error
 
int editor_run(timeline_t *tl, render_state_t *rs, editor_ui_state_t *ui);

 * Function: viewer_run
 * Purpose: Enter playback mode until user exits or switches
 * Parameters: tl, rs (render state)
 * Returns: 0 when user requests mode switch, negative on error
 
int viewer_run(timeline_t *tl, render_state_t *rs);
 */

#endif
