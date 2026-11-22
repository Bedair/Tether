#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The demo video's timeline, shared by scripts/voice.py and scripts/render_video.py (standard library only).

The timeline is the table in docs/DEMO_SCRIPT.md: "| m:ss-m:ss | scene | show | caption |". The caption is
also the voice-over text. It is split into sentences; each sentence is spoken (scripts/voice.py) and shown
as a burned-in caption while it is spoken (scripts/render_video.py), so the voice, the burned-in captions
and release/captions.srt use the same words. SPOKEN only changes how a word is pronounced, never what is
said (for example "ms" is read as "milliseconds").
"""
import hashlib
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROW = re.compile(r"^\|\s*(\d+):(\d\d)-(\d+):(\d\d)\s*\|\s*([^|]+?)\s*\|\s*([^|]*?)\s*\|\s*(.*?)\s*\|\s*$")
# Sentence ends: a full stop, question or exclamation mark followed by a space and a capital letter or digit.
SENTENCE_END = re.compile(r"(?<=[.!?])\s+(?=[A-Z0-9\"])")
# Pronunciation only (display text -> text given to the speech engine), applied in this order.
SPOKEN = [
    (re.compile(r"\bQNX 8\.0\b"), "QNX eight"),
    (re.compile(r"\bApache-2\.0\b"), "Apache two point oh"),
    (re.compile(r"\bTLS 1\.3\b"), "TLS one point three"),
    (re.compile(r"\bQEMU\b"), "Q emu"),
    (re.compile(r"\bdevctl\b"), "dev control"),
    (re.compile(r"(\d) ms\b"), r"\1 milliseconds"),
    (re.compile(r"(\d) s\b"), r"\1 seconds"),
    (re.compile(r"\bls\b"), "L S"),
    (re.compile(r"\bvs\.?\s"), "versus "),
]
VOICE_MODEL = "en_US-ljspeech-high"
# Piper adds random noise to each phoneme's duration (noise_w); 0 makes every clip the same length on every
# run, so a slot that fits once always fits (docs/DECISIONS.md, VIDEO.6). The other settings stay the voice's.
NOISE_W = 0.0


def timeline(path=None):
    path = path or os.path.join(ROOT, "docs", "DEMO_SCRIPT.md")
    rows = []
    with open(path, encoding="utf-8") as f:
        for ln in f:
            m = ROW.match(ln.rstrip("\n"))
            if m:
                a = int(m.group(1)) * 60 + int(m.group(2))
                b = int(m.group(3)) * 60 + int(m.group(4))
                cap = m.group(7).strip().strip('"')
                rows.append({"start": a, "end": b, "scene": m.group(5), "show": m.group(6), "caption": cap,
                             "sentences": sentences(cap)})
    if not rows:
        sys.exit(f"video: no timeline rows in {path}. fix: restore the table")
    return rows


def sentences(caption):
    return [s.strip() for s in SENTENCE_END.split(caption) if s.strip()]


def spoken(text):
    for pat, rep in SPOKEN:
        text = pat.sub(rep, text)
    return text


def clip_name(text):
    """File name of the voice clip of one sentence: depends on the spoken text, the voice model and NOISE_W."""
    h = hashlib.sha1(f"{VOICE_MODEL}\nnoise_w={NOISE_W}\n{spoken(text)}".encode("utf-8")).hexdigest()[:16]
    return f"{h}.wav"
