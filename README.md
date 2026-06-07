How a "VIDEDIT" works:

- Fixed allocation: MAX_TIMELINE_FRAMES = 4320 (3 min × 24 fps). Video slots are a flat indexed array, not a linked list, so frame lookup at playback is O(1).

- 24fps conversion: On load, every source frame is decoded and stamped to its nearest 1/24s slot using pts * 24 + 0.5. Missing slots are filled by hold-frame propagation. All converted RGBA frames are cached in a flat buffer per clip.

- Independent manipulation: Video and audio are placed via separate calls (timeline_place_video, timeline_place_audio) so you can drop audio without video or vice versa.

- Trim: timeline_place_video takes src_start_frame and src_end_frame to map only a subrange; timeline_clear_video blanks timeline ranges.


Usage:

```bash
 ./videdit some_video.mp4
```

- SPACE — play/pause
- ←/→ — scrub
- TAB — toggle view/edit mode
- Edit mode: 1/2/3 selects clip, T places video at playhead, A places audio, C clears 2 seconds (48 frames)


this was made with with ffmpeg and raylib

haven't tested it out fully yet, but it does alternate between forms in its current state
