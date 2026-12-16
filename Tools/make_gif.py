"""Makes the two GIFs of README.md in the folder Media out of recordings of the game.

Record first, each in both modes: RunPieTest.bat capture, capture after, capturerun, capturerun after. Then, with an ordinary
Python from any folder:  python Tools/make_gif.py
The same dash of both recordings stands one above the other, "before" on top, and the two are aligned by the key press: the
recorder noted when that was.
"""
import json
import os
import shutil
import subprocess

PROJECT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RECORDINGS = os.path.join(PROJECT, "Saved", "PieTest")
FFMPEG = shutil.which("ffmpeg") or r"C:\ffmpeg\bin\ffmpeg.exe"

# (result, recordings, seconds shown before the press of Q, seconds shown after it). The running character starts 1.2 s before.
GIFS = [("before_after.gif", "capture", 0.5, 2.5),
        ("run_outage.gif", "capturerun", 1.4, 2.5)]

WIDTH = 880
FRAME_RATE = 15
LARGEST_BYTES = 6 * 1000 * 1000

# Evens out the faint flicker of the still floor, over time only: edges stay sharp. A stronger one leaves ghosts of the character.
STILL_BACKGROUND = "hqdn3d=luma_spatial=0:chroma_spatial=0:luma_tmp=16:chroma_tmp=16"


def read_press(recording, mode):
    with open(os.path.join(RECORDINGS, "%s_%s.json" % (recording, mode))) as file:
        return json.load(file)["press"]


def make_gif(result, recording, seconds_before, seconds_after):
    inputs, parts = [], []
    for index, mode in enumerate(("before", "after")):
        start = read_press(recording, mode) - seconds_before
        inputs += ["-i", os.path.join(RECORDINGS, "%s_%s.mkv" % (recording, mode))]
        parts.append("[%d:v]fps=%d:start_time=%.3f,trim=start=%.3f:duration=%.3f,setpts=PTS-STARTPTS,scale=%d:-2:flags=lanczos,%s[row%d]"
                     % (index, FRAME_RATE, start, start, seconds_before + seconds_after, WIDTH, STILL_BACKGROUND, index))
    parts.append("[row0][row1]vstack,split[all][sample]")
    parts.append("[sample]palettegen[palette]")
    parts.append("[all][palette]paletteuse=dither=none:diff_mode=rectangle")

    path = os.path.join(PROJECT, "Media", result)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    subprocess.run([FFMPEG, "-y", "-hide_banner", "-loglevel", "error"] + inputs
                   + ["-filter_complex", ";".join(parts), "-loop", "0", path], check=True)
    size = os.path.getsize(path)
    print("%s: %.1f MB%s" % (path, size / 1e6, "" if size <= LARGEST_BYTES else ", TOO LARGE"))


for gif in GIFS:
    make_gif(*gif)
