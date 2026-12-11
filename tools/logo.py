# SPDX-License-Identifier: GPL-3.0-only
# The PHOSPHOR FM logo (assets/hub-image.png 240 px, and NAME-960.png): run from the repo root, python3 tools/logo.py
# (needs Pillow). The font is the firmware's caps font (app/pl_gfx.c), so the intro draws the same letters.
import re, math
from PIL import Image, ImageFilter
src = open('app/pl_gfx.c').read()
body = src[src.index('static const char *caps_glyph'):src.index('int g_caps(')] if 'static const char *caps_glyph' in src else src
AZ = re.findall(r'"([01]{15})"', body[body.index('AZ[26]'):body.index('D09[10]')])
D9 = re.findall(r'"([01]{15})"', body[body.index('D09[10]'):body.index('if (ch >=')])
EXTRA = {'-': "000000111000000", ' ': None}
def glyph(ch):
    if 'A' <= ch <= 'Z': return AZ[ord(ch)-65]
    if '0' <= ch <= '9': return D9[ord(ch)-48]
    return EXTRA.get(ch)
W = 240
def canvas(): return [[0.0]*W for _ in range(W)]
def fill(c, x, y, w, h, v=1.0):
    for yy in range(max(0,y), min(W,y+h)):
        row = c[yy]
        for xx in range(max(0,x), min(W,x+w)): row[xx] = max(row[xx], v)
def caps(c, s, x, y, sc, v=1.0):
    for ch in s:
        g = glyph(ch)
        if g:
            for r in range(5):
                for k in range(3):
                    if g[r*3+k] == '1': fill(c, x+k*sc, y+r*sc, sc, sc, v)
        x += 4*sc
def wordmark(c, word="PHOSPHOR", tag="VIDEO SYNTH\nFOR THE FM-1", wy=140):
    ws = 4; w = (8*4-1)*ws; wx = (W - w)//2
    caps(c, word, wx, wy, ws)
    fill(c, wx, wy+5*ws+7, w, 1)
    caps(c, "FM", wx + w + 4, wy, 2)
    line = col = 0
    for ch in tag:
        if ch == '\n': line += 1; col = 0; continue
        caps(c, ch, wx + (col*(w-6)*2+11)//22, wy+5*ws+14+line*14, 2)
        col += 1

# ---------------- icon A: CRT tube with a Lissajous trace
def icon_a(c):
    x0, y0, w, h = 66, 20, 108, 96
    # bezel: rounded rect outline 2 px
    r = 14
    for yy in range(y0, y0+h):
        for xx in range(x0, x0+w):
            dx = max(x0+r-xx, 0, xx-(x0+w-1-r)); dy = max(y0+r-yy, 0, yy-(y0+h-1-r))
            d = math.hypot(dx, dy)
            if r-2 <= d <= r and (dx or dy): c[yy][xx] = 1.0
            elif (dx == 0 and dy == 0) and (xx < x0+2 or xx >= x0+w-2 or yy < y0+2 or yy >= y0+h-2): c[yy][xx] = 1.0
    # dim scanlines inside
    for yy in range(y0+6, y0+h-6, 3): fill(c, x0+8, yy, w-16, 1, 0.12)
    # Lissajous 3:2, plotted as pixels
    cx, cy = x0+w/2, y0+h/2
    for i in range(4000):
        t = i/4000*2*math.pi
        px = cx + 40*math.sin(3*t + math.pi/2); py = cy + 34*math.sin(2*t)
        c[int(py)][int(px)] = 1.0
        c[int(py)][int(px)+1] = 1.0
    # little knobs under the screen
    for kx in (x0+18, x0+w-18):
        for yy in range(y0+h+3, y0+h+9):
            for xx in range(kx-3, kx+3): c[yy][xx] = 0.8

# ---------------- icon B: two ring sources, moire, in a disc
def icon_b(c):
    cx, cy, R = 120, 68, 50
    a, b = (cx-14, cy-6), (cx+16, cy+10)
    for yy in range(cy-R, cy+R+1):
        for xx in range(cx-R, cx+R+1):
            d = math.hypot(xx-cx, yy-cy)
            if d > R: continue
            if d > R-2: c[yy][xx] = 1.0; continue
            v = math.sin(math.hypot(xx-a[0], yy-a[1])*0.62) + math.sin(math.hypot(xx-b[0], yy-b[1])*0.62)
            if v > 0.55: c[yy][xx] = 1.0
            elif v > -0.2 and (xx+yy) % 2 == 0: c[yy][xx] = 0.35

# ---------------- icon C: PlayLoop's 4 x 4 cells as phosphor tiles, a wave of brightness running through them
def icon_c(c):
    GX0, GY0, CP, S = 120-51, 18, 26, 22
    for r in range(4):
        for k in range(4):
            x, y = GX0 + k*CP, GY0 + r*CP
            b = 0.5 + 0.5*math.sin((k + r*0.6) * 1.15 - 0.9)
            b = 0.12 + 0.88*b*b
            for yy in range(y, y+S):
                for xx in range(x, x+S):
                    ex = xx in (x, x+S-1); ey = yy in (y, y+S-1)
                    if ex and ey: continue                       # the corners clipped
                    if ex or ey: c[yy][xx] = max(0.45, b)
                    elif 2 <= xx-x < S-2 and 2 <= yy-y < S-2 and (yy-y) % 2 == 0: c[yy][xx] = b
def render(c, name, col=(40,255,100)):
    base = Image.new('L', (W, W))
    base.putdata([int(v*255) for row in c for v in row])
    def tint(img, k):
        return Image.merge('RGB', [img.point(lambda p, ch=ch: int(p*ch/255*k)) for ch in col])
    sharp = tint(base, 1.0)
    g1 = tint(base.filter(ImageFilter.GaussianBlur(2.2)), 0.9)
    g2 = tint(base.filter(ImageFilter.GaussianBlur(7)), 0.45)
    from PIL import ImageChops
    out = ImageChops.add(ImageChops.add(g2, g1), sharp)
    # the white-hot core: full brightness pixels lean to white
    core = base.point(lambda p: 255 if p > 250 else 0).filter(ImageFilter.GaussianBlur(0.6))
    out = Image.composite(Image.new('RGB', (W, W), (170, 255, 190)), out, core.point(lambda p: p*0.3))
    # scanlines
    px = out.load()
    for y in range(0, W, 2):
        for x in range(W):
            r, g, b = px[x, y]; px[x, y] = (int(r*0.86), int(g*0.86), int(b*0.86))
    out.save(f'{name}.png')
    big = base.resize((960, 960), Image.NEAREST)
    s4 = tint(big, 1.0)
    G1 = tint(big.filter(ImageFilter.GaussianBlur(8)), 0.9)
    G2 = tint(big.filter(ImageFilter.GaussianBlur(26)), 0.45)
    o4 = ImageChops.add(ImageChops.add(G2, G1), s4)
    core4 = big.point(lambda p: 255 if p > 250 else 0).filter(ImageFilter.GaussianBlur(2))
    o4 = Image.composite(Image.new('RGB', (960, 960), (170, 255, 190)), o4, core4.point(lambda p: p*0.3))
    sl = Image.new('L', (960, 960), 255); d = sl.load()
    for y in range(960):
        if y % 4 == 3:
            for x in range(960): d[x, y] = 175
    o4 = ImageChops.multiply(o4, Image.merge('RGB', [sl]*3))
    o4.save('assets/logo-960.png' if name == 'assets/hub-image' else f'{name}-960.png')

for name, ic in (('assets/hub-image', icon_a),):
    c = canvas(); ic(c); wordmark(c); render(c, name)
