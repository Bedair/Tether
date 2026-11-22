# Building the demo video

`release/tether-demo.mp4` (committed while under the 5 MB push limit; 1.8 MB) is rendered from real asciinema
recordings of `scripts/demo.sh` on the two QEMU nodes running QNX 8.0. Nothing is sped up, cut or staged:
each recording plays at real speed in its slot of the timeline in `docs/DEMO_SCRIPT.md`, and the last frame
is held until the slot ends. Captions are the script's caption column, burned in and also written to
`release/captions.srt`. Title cards are plain text frames. No music, no logos.

Tools (no host sudo): `pip install --user asciinema pyte pillow imageio-ffmpeg` (used: asciinema 2.4.0,
Pillow 10.2.0, imageio-ffmpeg 0.8.1, which ships its own ffmpeg binary). Font: DejaVu Sans / Sans Mono.

## Commands (as run; output in `evidence/M8.5/output.txt`)

```
scripts/nodes_up.sh                 # both QEMU nodes up, clocks synced
make build && scripts/deploy.sh     # current binaries on both nodes
scripts/demo.sh setup               # policies, demo data, Tether started on both nodes
scripts/record_demo.sh              # release/casts/scene1..7.cast (120x30), paced to fit each slot
python3 scripts/render_video.py     # release/tether-demo.mp4 (1920x1080 H.264, 10 fps) + release/captions.srt
$(python3 -c 'import imageio_ffmpeg; print(imageio_ffmpeg.get_ffmpeg_exe())') -hide_banner -i release/tether-demo.mp4 2>&1 | grep -E 'Duration|Stream'
```

Re-record one scene: `scripts/record_demo.sh 5`. If a recording is longer than its slot, the renderer
stops with the scene number; lower that scene's pause in `scripts/record_demo.sh` and re-record.

The header of each frame says where the scene ran: "real run on QNX 8.0 (two QEMU nodes)" when the scene
has commands on a node, "committed results of QNX 8.0 runs, shown on the host" for scene 6, which prints
the committed benchmark and fuzzing summaries.

Checked by `tests/host/test_render_video.sh` (part of `make verify-host`): the committed casts render to
exactly 2:45.00 at 1920x1080 H.264, one caption per timeline row, an over-long recording is refused.

The human watches the video, reviews every claim and uploads it to YouTube (docs/PLAN.md, [HUMAN]).
