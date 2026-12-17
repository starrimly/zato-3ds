"""Align Android game-output audio to a loop WAV and flag possible interruptions.

Usage: python tools/check_bgm_capture.py recording.flac baked_romfs/snd/ambi9_mp3.wav
Use only for a steady single-track segment. A zero run in an Android recording
can also originate in the recorder. Inspect the source offsets on both sides.
"""
import argparse
import csv
from collections import deque
from statistics import median
from pathlib import Path
import subprocess

import numpy as np

RATE = 4000
WINDOW = RATE // 4
STEP = WINDOW // 2


def decode(path, hz, channels):
    raw = subprocess.check_output(["ffmpeg", "-v", "error", "-xerror", "-i", str(path),
                                   "-ar", str(hz), "-ac", str(channels), "-f", "s16le", "-"])
    return np.frombuffer(raw, dtype="<i2").reshape(-1, channels)


def match(source, window):
    n = len(window)
    if len(source) > n * 8:
        k = 1 << (len(source) + n - 1).bit_length()
        dot = np.fft.irfft(np.fft.rfft(source, k) * np.fft.rfft(window[::-1], k), k)[n-1:len(source)]
    else:
        dot = np.correlate(source, window, "valid")
    sums = np.cumsum(np.r_[0., source * source])
    score = dot / (np.sqrt(sums[n:] - sums[:-n]) * np.linalg.norm(window) + 1e-9)
    best = score.argmax()
    return int(best), float(score[best])


def analyze(capture, track):
    raw = decode(capture, 48000, 2)
    silent = np.all(raw == 0, axis=1)
    edges = np.flatnonzero(np.diff(np.r_[False, silent, False])).reshape(-1, 2)
    print("capture_seconds", round(len(raw)/48000, 3))
    for start, end in edges:
        if end-start >= 144:
            print("leading" if not start else "digital_zero", round(start/48000, 4),
                  "seconds", end-start, "frames")
    ref = decode(track, RATE, 1).ravel().astype(float)
    # First differences suppress low-frequency ambience and DC.
    ref = np.diff(ref, append=ref[0])
    samples = np.diff(decode(capture, RATE, 1).ravel().astype(float))
    if len(samples) < 2*RATE or len(ref) < 2*RATE:
        raise ValueError("Need at least two seconds of music")
    offset, confidence = match(np.r_[ref, ref[:WINDOW]], samples[RATE:RATE+WINDOW])
    if confidence < .65:
        raise ValueError(f"No reliable source lock at 1 s ({confidence:.3f})")
    offset -= RATE
    scores = []
    previous = None
    recent = deque(maxlen=3)
    seams = 0
    jumps = 0
    weak_run = longest_weak = 0
    with capture.with_suffix(".alignment.csv").open("w", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["capture_s", "source_s", "correlation", "offset_ms"])
        for i in range(STEP, len(samples)-WINDOW, STEP):
            # Follow up to 40 ms of local jitter, including across a loop seam.
            radius = RATE // 25
            base = i + offset - radius
            segment = ref[(base + np.arange(WINDOW + 2*radius)) % len(ref)]
            j, score = match(segment, samples[i:i+WINDOW])
            pos = base + j
            if score >= .80:
                offset = pos - i
                # Periodic tones can give a spurious peak for one window.
                # Report persistent shifts with a centered three-point median.
                recent.append((i, offset))
            if score >= .80 and len(recent) == 3:
                center = recent[1][0]
                stable = center + median(x[1] for x in recent)
                if previous is not None:
                    prev_i, prev_pos = previous
                    # Use unwrapped source positions so a normal loop isn't
                    # reported as a backwards jump of an entire song.
                    delta_ms = (stable - prev_pos - (center - prev_i)) * 1000 / RATE
                    if abs(delta_ms) >= 10:
                        jumps += 1
                        print("offset_change", prev_i/RATE, center/RATE, delta_ms, "ms")
                    if stable // len(ref) > prev_pos // len(ref):
                        seams += 1
                        print("loop_crossing_between", prev_i/RATE, center/RATE)
                previous = center, stable
            if score >= .80:
                weak_run = 0
            else:
                weak_run += 1
                longest_weak = max(longest_weak, weak_run)
            scores.append(score)
            writer.writerow([i/RATE, (pos % len(ref))/RATE, round(score, 4), offset*1000/RATE])
    print("windows", len(scores), "below_0.80", sum(s < .80 for s in scores),
          "median", round(float(np.median(scores)), 4))
    print("loop_crossings", seams, "offset_changes_ge_10ms", jumps,
          "longest_weak_run_windows", longest_weak)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("track", type=Path)
    args = parser.parse_args()
    analyze(args.capture, args.track)
