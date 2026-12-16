"""Makes Media/before_after.gif for README.md out of the two recordings of "RunPieTest.bat capture" and "capture after".

Run it with an ordinary Python from any folder:  python Tools/make_gif.py
The same dash of both recordings stands one above the other, "before" on top, and both start from the key press: the recorder
noted when that was. Between the pieces the character returns to the start of the lane, which is left out.
"""
import json
import os
import shutil
import subprocess

PROJECT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RECORDINGS = os.path.join(PROJECT, "Saved", "PieTest")
RESULT = os.path.join(PROJECT, "Media", "before_after.gif")
FFMPEG = shutil.which("ffmpeg") or r"C:\ffmpeg\bin\ffmpeg.exe"

SECONDS_BEFORE_PRESS = 0.5
SECONDS_AFTER_PRESS = 2.0
WIDTH = 880
LARGEST_BYTES = 6 * 1000 * 1000

# Evens out the faint flicker of the still floor, over time only: edges stay sharp. A stronger one leaves ghosts of the character.
STILL_BACKGROUND = "hqdn3d=luma_spatial=0:chroma_spatial=0:luma_tmp=16:chroma_tmp=16"

# The second rate is for a file that comes out too large with the first one.
FRAME_RATES = (15, 12)


def read_presses(mode):
    with open(os.path.join(RECORDINGS, "capture_%s.json" % mode)) as file:
        return json.load(file)


def filter_graph(presses_by_input, frame_rate):
    """Cuts the pieces out of each recording, joins them, puts one recording above the other and picks the colors."""
    parts = []
    for index, presses in enumerate(presses_by_input):
        for number, press in enumerate(presses):
            parts.append("[%d:v]fps=%d:start_time=%.3f,trim=start=%.3f:duration=%.3f,setpts=PTS-STARTPTS[piece%d_%d]"
                         % (index, frame_rate, press - SECONDS_BEFORE_PRESS, press - SECONDS_BEFORE_PRESS,
                            SECONDS_BEFORE_PRESS + SECONDS_AFTER_PRESS, index, number))
        pieces = "".join("[piece%d_%d]" % (index, number) for number in range(len(presses)))
        parts.append("%sconcat=n=%d:v=1,scale=%d:-2:flags=lanczos,%s[row%d]" % (pieces, len(presses), WIDTH, STILL_BACKGROUND, index))
    parts.append("[row0][row1]vstack,split[all][sample]")
    parts.append("[sample]palettegen=max_colors=96[palette]")
    parts.append("[all][palette]paletteuse=dither=none:diff_mode=rectangle")
    return ";".join(parts)


def main():
    before, after = read_presses("before"), read_presses("after")
    if before["burst"] != after["burst"] or len(before["presses"]) != len(after["presses"]):
        raise SystemExit("the two recordings were made with different settings; record both again")

    os.makedirs(os.path.dirname(RESULT), exist_ok=True)
    for frame_rate in FRAME_RATES:
        subprocess.run([FFMPEG, "-y", "-hide_banner", "-loglevel", "error",
                        "-i", os.path.join(RECORDINGS, "capture_before.mkv"), "-i", os.path.join(RECORDINGS, "capture_after.mkv"),
                        "-filter_complex", filter_graph([before["presses"], after["presses"]], frame_rate), "-loop", "0", RESULT], check=True)
        size = os.path.getsize(RESULT)
        print("%s: %.1f MB at %d frames per second, %d ms without packets" % (RESULT, size / 1e6, frame_rate, before["burst"]))
        if size <= LARGEST_BYTES:
            break


main()
