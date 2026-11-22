# Building the demo video

`release/tether-demo.mp4` (committed while under the 5 MB push limit) is 2:46, 1920x1080 H.264 at 10 fps
with a mono AAC voice track. Its timeline, scenes and captions are the table in `docs/DEMO_SCRIPT.md`.

- **Terminal scenes** (`01-nodes` to `06-restart`) are real asciinema recordings of `demo/NN-name.sh` on the
  two QEMU nodes running QNX 8.0, played at real speed; the last frame is held until the slot ends. Nothing
  is sped up, cut or staged. 88x20 terminal drawn with DejaVu Sans Mono at 34 px, so no command line is
  cut off (`tests/qnx/M8.3.sh` checks that every command fits 88 columns). Setup and `sudo` are off-screen:
  `demo/00-setup.sh`, and the helpers in `demo/node/` (listed in `docs/DEMO_SCRIPT.md`).
- **Slides** (`opening`, `architecture`, `compare`, `end`) are drawn by `scripts/render_video.py` with
  Pillow shapes and text. No logos, no third-party images. The end card fills the whole frame.
- **Charts** (`chart-latency`, `chart-priority`) are drawn by the same script from committed files only;
  each chart names its source on screen. No value is typed into the script:

  | Chart | Source file | What is read |
  |---|---|---|
  | Round trip p50 per operation, remote vs local | `evidence/M5.4/bench/summary.txt` | `lat op=<op> ... p50=` lines (open, read64, read4k, write64, stat, devctl) |
  | Silent link cut, 10 runs | `evidence/M5.4/bench/cut-runs.txt` | `detect_ms=` and `recover_ms=` of each `run=N` line |
  | Priority: remote read p50 under the same load | `evidence/AUDIT.2/output.txt` | `runN-{P,N}-p{30,10}` p50 per run (median and min-max over 5 runs, cross-checked against the test's own summary lines 86-89) and `idle-P-p30` p50 (the unloaded baseline) |
  | Fuzzing totals | `evidence/M2.2/fuzz_proto.log`, `evidence/M2.2/fuzz_policy.log` | the last `Done N runs in S second(s)` line; crashes = sanitizer or crash-artifact lines (0) |

- **Captions and voice**: the caption column is the voice-over. `scripts/voice.py` speaks each sentence
  with Piper into `build/video/voice/` (one WAV per sentence, cached by a hash of the text). The renderer
  puts the clips one after the other from 0.4 s into each slot (0.3 s apart), burns each sentence in while
  it is spoken, writes the same times to `release/captions.srt`, and refuses a slot whose speech does not
  fit. Pronunciation hints (for example "ms" read as "milliseconds") are in `scripts/video_timeline.py`;
  they never change the words. Piper's phoneme-duration noise is set to 0 (`NOISE_W` in
  `scripts/video_timeline.py`), so every clip has the same length on every run and a slot that fits once
  always fits. `scripts/video_fit.py` prints each slot against its speech and checks that
  `release/captions.srt` holds exactly the script's sentences. No music.

Scene 6 caption (VIDEO.1): "With priority propagation and the same load, a high-priority remote read took
4.2 ms at the median, a low-priority one 12.9 ms. Unloaded: 5.1 ms, so it keeps its latency." Numbers from
`evidence/AUDIT.2/output.txt`: line 86 (priority 30 with propagation, p50 median 4244 us over 5 runs),
line 88 (priority 10 with propagation, p50 median 12944 us), line 63 (`idle-P-p30` p50 5074 us, no load).
"Keeps its latency" holds because the loaded median (4.2 ms) is not above the unloaded p50 (5.1 ms); the
test checks it (line 95). QEMU, not representative.

## Tools (no host sudo, no cloud service)

| Tool | Version | Licence | Install |
|---|---|---|---|
| asciinema | 2.4.0 | GPL-3.0 | `pip install --user asciinema` |
| pyte | 0.8.2 | LGPL-3.0 | `pip install --user pyte` |
| Pillow | 10.2.0 | HPND (MIT-CMU) | Ubuntu's python3-pil |
| imageio-ffmpeg | 0.8.1 (ships an ffmpeg binary) | BSD-2-Clause; ffmpeg GPL | `pip install --user imageio-ffmpeg` |
| Piper (piper-tts) | 1.8.0 | GPL-3.0-or-later | `python3 -m venv ~/.local/share/tether-tts && ~/.local/share/tether-tts/bin/pip install piper-tts` |
| Piper voice `en_US-ljspeech-high` | rhasspy/piper-voices | MIT (voices repository); trained on the LJ Speech dataset, public domain | `cd ~/.local/share/tether-tts/voices && ../bin/python -m piper.download_voices en_US-ljspeech-high` |

The tools only produce the video; none of them is part of Tether or linked into it. Fonts: DejaVu Sans
and Sans Mono (Ubuntu's fonts-dejavu-core). The chart colours (#3987e5, #d95926 on #1a1a19) pass a
colour-vision-deficiency and contrast check (docs/DECISIONS.md).

## Commands (as run; output in `evidence/VIDEO.4/` and `evidence/VIDEO.7/`)

```
scripts/nodes_up.sh                 # both QEMU nodes up, clocks synced
make build && scripts/deploy.sh     # current binaries on both nodes
demo/00-setup.sh                    # off-screen: users, keys, B's demo policy, helpers, Tether on both nodes
demo/record.sh                      # release/casts/NN-name.cast (88x20), paced to fit each slot
python3 scripts/voice.py            # build/video/voice/*.wav (Piper, local)
python3 scripts/render_video.py     # release/tether-demo.mp4 + release/captions.srt
python3 scripts/video_fit.py        # every slot fits its speech; captions.srt == the script's sentences
$(python3 -c 'import imageio_ffmpeg; print(imageio_ffmpeg.get_ffmpeg_exe())') -hide_banner -i release/tether-demo.mp4 2>&1 | grep -E 'Duration|Stream'
```

Re-record one scene: `demo/record.sh 05-cut`. If a recording is longer than its slot, the renderer stops
with the scene name; lower that scene's pause in `demo/record.sh` and re-record. Preview one slide:
`python3 scripts/render_video.py --preview chart-priority --out /tmp/p.png`.

Checked by `tests/host/test_render_video.sh` (part of `make verify-host`) and, frame by frame, by
`scripts/check_video_frames.py` (`evidence/VIDEO.7/`); voice timing by `scripts/video_fit.py` (`evidence/VIDEO.6/`).

The human watches the video, reviews every claim and uploads it to YouTube (docs/PLAN.md, [HUMAN]).
