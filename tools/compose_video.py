#!/usr/bin/env python3
"""Compose the launch video: intro cards + real gameplay + outro cards, with crossfades. No audio (no music rights issues).
Usage: python tools/compose_video.py intro.mp4 gameplay.mp4 outro.mp4 out.mp4"""
import re, subprocess, sys, imageio_ffmpeg
ff = imageio_ffmpeg.get_ffmpeg_exe()
a, b, c, out = sys.argv[1:5]
def dur(p):
    r = subprocess.run([ff, "-i", p], capture_output=True, text=True).stderr
    h, m, s = re.search(r"Duration: (\d+):(\d+):([\d.]+)", r).groups()
    return int(h) * 3600 + int(m) * 60 + float(s)
da, db, dc = dur(a), dur(b), dur(c); X = 0.8
fc = (f"[0:v]fps=30,format=yuv420p[v0];[1:v]fps=30,format=yuv420p[v1];[2:v]fps=30,format=yuv420p[v2];"
      f"[v0][v1]xfade=transition=fade:duration={X}:offset={da - X:.3f}[x1];"
      f"[x1][v2]xfade=transition=fade:duration={X}:offset={da + db - 2 * X:.3f}[v]")
subprocess.run([ff, "-y", "-i", a, "-i", b, "-i", c, "-filter_complex", fc, "-map", "[v]", "-c:v", "libx264", "-crf", "16", "-preset", "slow",
                "-pix_fmt", "yuv420p", "-movflags", "+faststart", out], check=True, capture_output=True)
print(f"intro {da:.1f}s + gameplay {db:.1f}s + outro {dc:.1f}s -> {out} ({da + db + dc - 2 * X:.1f}s)")
