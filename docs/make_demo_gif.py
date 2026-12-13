"""Regenerate docs/demo.gif from real command output.

The GIF is a rendering of actual output, not a mock-up. To refresh it:

    mkdir -p /tmp/cap
    make -s build/test_w25q16dv && ./build/test_w25q16dv > /tmp/cap/test.txt
    make -s build/host_demo && ./build/host_demo > /tmp/cap/example.txt
    make -s coverage | grep "Lines executed" | head -1 > /tmp/cap/cov.txt
    python3 docs/make_demo_gif.py /tmp/cap docs/demo.gif   # needs Pillow

Uses DejaVu Sans Mono (fonts-dejavu-core on Debian/Ubuntu).
"""
import sys
from PIL import Image, ImageDraw, ImageFont

cap, out = sys.argv[1], sys.argv[2]
read = lambda n: open(f"{cap}/{n}", encoding="utf8").read().rstrip("\n").split("\n")

FONT = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", 15)
COLS, ROWS = 78, 18
CW = round(FONT.getlength("M")); LH = 21
PAD, BAR = 16, 30
W, H = PAD * 2 + CW * COLS, BAR + PAD * 2 + LH * ROWS
BG, FG, DIM = (24, 26, 33), (220, 223, 228), (130, 136, 150)
GREEN, PROMPT, RED = (120, 210, 130), (110, 170, 255), (240, 110, 110)

def color(line):
    if line.startswith("$ "): return PROMPT
    if line.startswith("PASS") or line == "OK" or "0 failed" in line or "100.00%" in line: return GREEN
    if line.startswith("FAIL"): return RED
    if line.startswith("#"): return DIM
    return FG

def render(lines, cursor=False):
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, W, BAR], fill=(38, 41, 51))
    for i, c in enumerate([(255, 95, 86), (255, 189, 46), (39, 201, 63)]):
        d.ellipse([14 + i * 20, 10, 26 + i * 20, 22], fill=c)
    d.text((W // 2, 15), "W25Q16DV driver - host tests against a simulated chip", font=FONT, fill=DIM, anchor="mm")
    view = lines[-ROWS:]
    for r, line in enumerate(view):
        y = BAR + PAD + r * LH
        if line.startswith("$ "):
            d.text((PAD, y), "$", font=FONT, fill=PROMPT)
            d.text((PAD + CW * 2, y), line[2:], font=FONT, fill=FG)
        else:
            d.text((PAD, y), line, font=FONT, fill=color(line))
    if cursor:
        r = len(view) - 1
        x = PAD + CW * len(view[-1]) + 2
        y = BAR + PAD + r * LH
        d.rectangle([x, y + 2, x + CW - 2, y + LH - 3], fill=FG)
    return img

frames, durs = [], []
def snap(lines, ms, cursor=False):
    frames.append(render(lines, cursor)); durs.append(ms)

screen = []
def type_cmd(cmd, comment=None):
    if comment:
        screen.append(f"# {comment}")
    screen.append("$ ")
    snap(screen, 400, True)
    for i in range(1, len(cmd) + 1, 2):
        screen[-1] = "$ " + cmd[:i]
        snap(screen, 55, True)
    screen[-1] = "$ " + cmd
    snap(screen, 350, True)

def emit(lines, per=60, step=1):
    for i in range(0, len(lines), step):
        screen.extend(lines[i:i + step])
        snap(screen, per)

type_cmd("make test", "37 unit tests: real driver code, simulated W25Q16DV on the SPI bus")
emit(read("test.txt"), per=70, step=2)
snap(screen, 1800)
screen.append("")
type_cmd("make coverage | tail -1")
emit(read("cov.txt"))
snap(screen, 1400)
screen.append("")
type_cmd("make example", "init -> erase -> write -> fast read -> power down")
emit(read("example.txt"), per=500)
screen.append("$ ")
snap(screen, 3500, True)

pal = [f.quantize(colors=32, method=Image.Quantize.MEDIANCUT) for f in frames]
pal[0].save(out, save_all=True, append_images=pal[1:], duration=durs, loop=0, optimize=True, disposal=1)
print(len(frames), "frames", W, "x", H)
