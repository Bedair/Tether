#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Voice-over for the demo video, generated locally with the Piper text-to-speech engine (no cloud service).

  scripts/voice.py [--out build/video/voice]

Speaks every caption sentence of docs/DEMO_SCRIPT.md (scripts/video_timeline.py) into one WAV file per
sentence, named by a hash of the spoken text and the voice, so an unchanged sentence is not generated
again. scripts/render_video.py places the clips on the timeline. Piper and the voice are installed without
host sudo (release/BUILD_VIDEO.md):
  python3 -m venv ~/.local/share/tether-tts && ~/.local/share/tether-tts/bin/pip install piper-tts
  cd ~/.local/share/tether-tts/voices && ../bin/python -m piper.download_voices en_US-ljspeech-high
TETHER_TTS=<dir> overrides ~/.local/share/tether-tts. The script re-runs itself with that venv's python.
"""
import argparse
import os
import sys
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import video_timeline as vt  # noqa: E402

TTS = os.environ.get("TETHER_TTS", os.path.expanduser("~/.local/share/tether-tts"))
MODEL = os.path.join(TTS, "voices", vt.VOICE_MODEL + ".onnx")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(vt.ROOT, "build", "video", "voice"))
    a = ap.parse_args()
    try:
        from piper import PiperVoice
        from piper.config import SynthesisConfig
    except ImportError:
        py = os.path.join(TTS, "bin", "python")
        if os.path.realpath(sys.prefix) != os.path.realpath(TTS) and os.path.exists(py):
            os.execv(py, [py, "-I", os.path.abspath(__file__)] + sys.argv[1:])
        sys.exit(f"voice: Piper is not installed in {TTS}. fix: python3 -m venv {TTS} && {TTS}/bin/pip install piper-tts")
    if not os.path.isfile(MODEL):
        sys.exit(f"voice: no voice model {MODEL}. fix: cd {TTS}/voices && ../bin/python -m piper.download_voices {vt.VOICE_MODEL}")
    os.makedirs(a.out, exist_ok=True)
    voice = None
    made = kept = 0
    total = 0.0
    for row in vt.timeline():
        for s in row["sentences"]:
            p = os.path.join(a.out, vt.clip_name(s))
            if not os.path.isfile(p):
                if voice is None:
                    voice = PiperVoice.load(MODEL)
                tmp = p + ".tmp"
                with wave.open(tmp, "wb") as w:
                    voice.synthesize_wav(vt.spoken(s), w, syn_config=SynthesisConfig(noise_w_scale=vt.NOISE_W))
                os.replace(tmp, p)
                made += 1
            else:
                kept += 1
            with wave.open(p, "rb") as w:
                total += w.getnframes() / w.getframerate()
    print(f"voice: {made} clip(s) generated, {kept} unchanged, {total:.1f} s of speech -> {os.path.relpath(a.out, vt.ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
