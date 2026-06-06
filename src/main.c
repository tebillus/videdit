/* main.c
 * Entry point, playback view, and editing view
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "videdit.h"

#define FRAME_DT  (1.0 / 24.0)   /* seconds per 24fps frame */

/* --- Editor UI helpers --- */

#define TIMELINE_HEIGHT    80
#define TIMELINE_PAD_X     40
#define TIMELINE_PAD_TOP   120
#define FRAME_W            2     /* pixels per timeline frame */
#define PLAYHEAD_W         2

static void draw_timeline(timeline_t *tl, int screen_w, int screen_h,
                          int mouse_x, int mouse_y, editor_ui_state_t *ui)
{
    (void) screen_h;
    (void) ui;
    int x = TIMELINE_PAD_X;
    int y = TIMELINE_PAD_TOP;
    int w = screen_w - TIMELINE_PAD_X * 2;
    int h = TIMELINE_HEIGHT;

    /* Background bar */
    DrawRectangle(x, y, w, h, DARKGRAY);

    /* Draw video slot occupancy */
    for (uint32_t i = 0; i < MAX_TIMELINE_FRAMES; ++i) {
        const video_slot_t *slot = &tl->video_slots[i];
        int px = x + (int)((float) i / MAX_TIMELINE_FRAMES * w);
        int pw = (int)((float) (i + 1) / MAX_TIMELINE_FRAMES * w) - px;
        if (pw < 1) pw = 1;
        if (slot->kind == FRAME_CLIP) {
            Color clip_color = (slot->clip_id & 1) ? ORANGE : SKYBLUE;
            DrawRectangle(px, y, pw, h / 2, clip_color);
        } else {
            DrawRectangle(px, y, pw, h / 2, DARKGRAY);
        }
    }

    /* Audio occupancy (lower half) */
    for (size_t s = 0; s < tl->audio_segment_count; ++s) {
        const audio_segment_t *seg = &tl->audio_segments[s];
        float t0 = (float) seg->timeline_start_sample / MAX_AUDIO_SAMPLES;
        float t1 = (float) (seg->timeline_start_sample + seg->sample_count)
                   / MAX_AUDIO_SAMPLES;
        int px0 = x + (int)(t0 * w);
        int px1 = x + (int)(t1 * w);
        DrawRectangle(px0, y + h / 2, px1 - px0, h / 2, DARKGREEN);
    }

    /* Playhead */
    int ph_x = x + (int)((float) tl->current_frame / MAX_TIMELINE_FRAMES * w);
    DrawRectangle(ph_x - PLAYHEAD_W / 2, y - 10, PLAYHEAD_W, h + 20, RED);

    /* Click to scrub timeline */
    if (IsMouseButtonDown(MOUSE_LEFT_BUTTON)) {
        if (mouse_x >= x && mouse_x <= x + w && mouse_y >= y && mouse_y <= y + h) {
            float ratio = (float) (mouse_x - x) / w;
            uint32_t frame = (uint32_t) (ratio * MAX_TIMELINE_FRAMES);
            timeline_seek(tl, frame);
        }
    }
}

static void draw_preview(timeline_t *tl, render_state_t *rs)
{
    unsigned char rgba[PREVIEW_WIDTH * PREVIEW_HEIGHT * 4];
    const video_slot_t *slot = &tl->video_slots[tl->current_frame];
    if (slot->kind == FRAME_CLIP && slot->clip_id < tl->clip_count) {
        clip_t *c = &tl->clips[slot->clip_id];
        decoder_get_frame_rgba(c, slot->frame_idx, rgba);
        render_upload_frame(rs, rgba, PREVIEW_WIDTH, PREVIEW_HEIGHT);
    } else {
        memset(rgba, 32, sizeof(rgba));
        render_upload_frame(rs, rgba, PREVIEW_WIDTH, PREVIEW_HEIGHT);
    }

    int ww = GetScreenWidth();
    int preview_w = ww - TIMELINE_PAD_X * 2;
    int preview_h = preview_w * PREVIEW_HEIGHT / PREVIEW_WIDTH;
    if (preview_h > TIMELINE_PAD_TOP - 40) {
        preview_h = TIMELINE_PAD_TOP - 40;
        preview_w = preview_h * PREVIEW_WIDTH / PREVIEW_HEIGHT;
    }
    int px = (ww - preview_w) / 2;
    int py = 10;

    if (rs->texture_valid) {
        DrawTexturePro(rs->video_texture,
                       (Rectangle){ 0, 0, PREVIEW_WIDTH, PREVIEW_HEIGHT },
                       (Rectangle){ px, py, preview_w, preview_h },
                       (Vector2){ 0, 0 }, 0.0f, WHITE);
    }
}

/* --- App helpers --- */

/* Function: load_source_clips
 * Purpose: Pre-load any files passed on command line as 24fps clips
 * Parameters: tl, argc, argv
 * Returns: ERR_OK or first error encountered
 */
static int load_source_clips(timeline_t *tl, int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        uint32_t cid;
        int err = timeline_add_clip(tl, argv[i], &cid);
        if (err != ERR_OK) {
            fprintf(stderr, "main: failed to add clip slot for %s\n", argv[i]);
            return err;
        }
        err = decoder_load_clip(argv[i], &tl->clips[cid], PREVIEW_WIDTH, PREVIEW_HEIGHT);
        if (err != ERR_OK) {
            fprintf(stderr, "main: failed to decode clip %s\n", argv[i]);
            return err;
        }
        fprintf(stderr, "main: loaded clip %u '%s' => %u frames @ 24fps, %u audio samples\n",
                cid, argv[i], tl->clips[cid].frame_count, tl->clips[cid].audio_sample_count);
    }
    return ERR_OK;
}

/* --- Viewer --- */

/* Function: viewer_run
 * Purpose: Enter playback mode until user exits or switches
 * Parameters: tl, rs (render state)
 * Returns: 0 when user requests mode switch, negative on error
 */
int viewer_run(timeline_t *tl, render_state_t *rs)
{
    double accumulator = 0.0;
    double last_time = GetTime();

    unsigned char *rgba = malloc((size_t) PREVIEW_WIDTH * PREVIEW_HEIGHT * 4);

    int switch_requested = 0;
    while (!WindowShouldClose() && !switch_requested) {
        double now = GetTime();
        double dt = now - last_time;
        last_time = now;

        /* Input handling */
        if (IsKeyPressed(KEY_SPACE)) {
            tl->playing = !tl->playing;
        }
        if (IsKeyPressed(KEY_LEFT)) {
            if (tl->current_frame > 0) {
                timeline_seek(tl, tl->current_frame - 1);
            }
            tl->playing = false;
        }
        if (IsKeyPressed(KEY_RIGHT)) {
            timeline_seek(tl, tl->current_frame + 1);
        }
        if (IsKeyPressed(KEY_TAB)) {
            switch_requested = 1;
        }

        /* Playback clock */
        if (tl->playing) {
            accumulator += dt;
            while (accumulator >= FRAME_DT) {
                int end = timeline_advance(tl);
                if (end) {
                    tl->playing = false;
                }
                accumulator -= FRAME_DT;
            }
        }

        /* Compose current frame from timeline */
        const video_slot_t *slot = &tl->video_slots[tl->current_frame];
        if (slot->kind == FRAME_CLIP && slot->clip_id < tl->clip_count) {
            clip_t *c = &tl->clips[slot->clip_id];
            decoder_get_frame_rgba(c, slot->frame_idx, rgba);
            render_upload_frame(rs, rgba, PREVIEW_WIDTH, PREVIEW_HEIGHT);
        } else {
            memset(rgba, 32, (size_t) PREVIEW_WIDTH * PREVIEW_HEIGHT * 4);
            render_upload_frame(rs, rgba, PREVIEW_WIDTH, PREVIEW_HEIGHT);
        }

        BeginDrawing();
        ClearBackground(BLACK);

        /* Draw centered video */
        if (rs->texture_valid) {
            int ww = GetScreenWidth();
            int wh = GetScreenHeight();
            float scale = fminf((float) ww / PREVIEW_WIDTH, (float) wh / PREVIEW_HEIGHT);
            int dw = (int)(PREVIEW_WIDTH * scale);
            int dh = (int)(PREVIEW_HEIGHT * scale);
            int dx = (ww - dw) / 2;
            int dy = (wh - dh) / 2;
            DrawTexturePro(rs->video_texture,
                           (Rectangle){ 0, 0, PREVIEW_WIDTH, PREVIEW_HEIGHT },
                           (Rectangle){ dx, dy, dw, dh },
                           (Vector2){ 0, 0 }, 0.0f, WHITE);
        }

        /* HUD overlay */
        DrawText("VIEW MODE", 20, 20, 24, YELLOW);
        DrawText(TextFormat("Frame: %u / %u", tl->current_frame, MAX_TIMELINE_FRAMES),
                 20, 50, 20, GREEN);
        DrawText(tl->playing ? "[PLAYING]" : "[PAUSED]", 20, 80, 20, RED);
        DrawText("SPACE: play/pause   <-/->: scrub   TAB: switch to editor",
                 20, GetScreenHeight() - 40, 16, GRAY);

        EndDrawing();
    }

    free(rgba);
    return 0;
}

/* --- Editor --- */

/* Function: editor_run
 * Purpose: Enter editing mode until user exits or switches
 * Parameters: tl, rs, ui
 * Returns: 0 when user requests mode switch, negative on error
 */
int editor_run(timeline_t *tl, render_state_t *rs, editor_ui_state_t *ui)
{
    int switch_requested = 0;
    while (!WindowShouldClose() && !switch_requested) {
        int mx = GetMouseX();
        int my = GetMouseY();

        if (IsKeyPressed(KEY_TAB)) {
            switch_requested = 1;
        }
        if (IsKeyPressed(KEY_SPACE)) {
            tl->playing = !tl->playing;
        }
        if (IsKeyPressed(KEY_LEFT)) {
            if (tl->current_frame > 0) {
                timeline_seek(tl, tl->current_frame - 1);
            }
            tl->playing = false;
        }
        if (IsKeyPressed(KEY_RIGHT)) {
            timeline_seek(tl, tl->current_frame + 1);
        }

        /* Trim hotkeys: place selected range onto timeline for test */
        if (IsKeyPressed(KEY_T) && ui->selected_clip >= 0
            && (size_t) ui->selected_clip < tl->clip_count) {
            /* Use full clip as default trim */
            timeline_place_video(tl, (uint32_t) ui->selected_clip,
                                 0, tl->clips[ui->selected_clip].frame_count,
                                 tl->current_frame);
        }
        if (IsKeyPressed(KEY_A) && ui->selected_clip >= 0
            && (size_t) ui->selected_clip < tl->clip_count) {
            timeline_place_audio(tl, (uint32_t) ui->selected_clip,
                                 0, tl->clips[ui->selected_clip].audio_sample_count,
                                 tl->playhead_sample);
        }
        if (IsKeyPressed(KEY_C)) {
            timeline_clear_video(tl, tl->current_frame, tl->current_frame + 48);
        }

        /* Select clip */
        if (IsKeyPressed(KEY_ONE)) ui->selected_clip = 0;
        if (IsKeyPressed(KEY_TWO)) ui->selected_clip = 1;
        if (IsKeyPressed(KEY_THREE)) ui->selected_clip = 2;

        /* Advance playback */
        if (tl->playing) {
            timeline_advance(tl);
        }

        BeginDrawing();
        ClearBackground(BLACK);

        draw_preview(tl, rs);
        draw_timeline(tl, GetScreenWidth(), GetScreenHeight(), mx, my, ui);

        DrawText("EDIT MODE", 20, 20, 24, YELLOW);
        DrawText(TextFormat("Sel clip: %d", ui->selected_clip), 20, 50, 20, WHITE);
        DrawText("TAB: view mode   SPACE: play/pause   T: place video   A: place audio",
                 20, GetScreenHeight() - 40, 16, GRAY);
        DrawText("1/2/3: select clip   C: clear 2s",
                 20, GetScreenHeight() - 20, 16, GRAY);

        EndDrawing();
    }
    return 0;
}

/* --- Entry point --- */

/* Function: main
 * Purpose: Initialize project, then loop between view and edit modes
 */
int main(int argc, char **argv)
{
    timeline_t timeline;
    render_state_t render;
    editor_ui_state_t editor_ui;

    int err = timeline_init(&timeline);
    if (err != ERR_OK) {
        fprintf(stderr, "main: timeline_init failed\n");
        return 1;
    }

    if (argc > 1) {
        err = load_source_clips(&timeline, argc, argv);
        if (err != ERR_OK) {
            timeline_free(&timeline);
            return 1;
        }
    }

    /* Default test composition if no args: empty project waiting for user */
    err = render_init(&render, 1280, 720, "videdit — 3m@24fps");
    if (err != ERR_OK) {
        fprintf(stderr, "main: render_init failed\n");
        timeline_free(&timeline);
        return 1;
    }

    editor_init_ui(&editor_ui);

    enum { MODE_VIEWER = 0, MODE_EDITOR = 1 };
    int mode = MODE_VIEWER;

    while (!WindowShouldClose()) {
        if (mode == MODE_VIEWER) {
            viewer_run(&timeline, &render);
            if (!WindowShouldClose()) {
                mode = MODE_EDITOR;
            }
        } else {
            editor_run(&timeline, &render, &editor_ui);
            if (!WindowShouldClose()) {
                mode = MODE_VIEWER;
            }
        }
    }

    render_destroy(&render);
    timeline_free(&timeline);
    return 0;
}
