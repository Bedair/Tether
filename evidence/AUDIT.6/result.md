# AUDIT.6 video

No re-render needed. Since the render commit cc57bc6 nothing the video shows has changed: release/captions.srt,
release/casts/, docs/DEMO_SCRIPT.md, scripts/demo.sh and the files scene 6 prints
(evidence/M5.4/bench/summary.txt, evidence/M5.3/summary.txt, evidence/M2.2/) have no commits after it
(output.txt: 0). The audit's corrections are to README/DEVPOST ranges built from later re-runs; the
numbers scene 6 shows are labelled as the committed M5.4/M5.3/M2.2 results and remain true as shown.
ffprobe (output.txt): 00:02:45.00 (target 2:45 +/- 5 s), H.264 1920x1080 (1080p), 10 fps; 1789289 bytes,
under the 5 MB push limit, committed (release/BUILD_VIDEO.md said "git-ignored"; corrected).
Checked by a fresh audit session, 2026-11-22.
