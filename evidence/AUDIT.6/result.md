# AUDIT.6 result (session 4, 2026-11-23)

- No re-render needed: no caption or shown claim changed in this audit. Every caption sentence reproduced
  in AUDIT.1 session 4 (docs/CLAIMS_AUDIT.md, "S4:"), and since the video commit aba1723 no commit touched
  release/captions.srt, release/casts/, docs/DEMO_SCRIPT.md, scripts/render_video.py or the chart sources
  (evidence/M5.4/bench, evidence/AUDIT.2, evidence/M2.2): count 0 in output.txt.
- release/tether-demo.mp4 is committed (working-tree blob 2d3dbf0 equals HEAD's), 2 739 570 bytes, under the
  5 MB push limit.
- ffprobe (imageio-ffmpeg): duration 00:02:46.00 (under 2:55 and under the contest's 3 minutes),
  H.264 1920x1080, AAC voice track.
- Result: PASS.
