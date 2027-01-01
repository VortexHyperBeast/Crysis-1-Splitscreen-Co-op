# The page CONTROLS as a picture: controls-test draw 960 540 crouch | python3 controls-draw.py 960 540 out.jpg
import os, sys
from PIL import Image, ImageDraw, ImageFont
W, H, out = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
here = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'Mod', 'Game', 'Textures', 'SplitScreen')
im = Image.new('RGBA', (W, H), (60, 80, 60, 255))
sx, sy = W / 800, H / 600
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf'
for line in sys.stdin:
    f = line.rstrip('\n').split(' ')
    if f[0] == 'R':
        x, y, w, h, r, g, b, a = map(float, f[1:9])
        x0, y0, x1, y1 = round(x * sx), round(y * sy), round((x + w) * sx), round((y + h) * sy)
        if x1 > x0 and y1 > y0: im.alpha_composite(Image.new('RGBA', (x1 - x0, y1 - y0), tuple(int(min(1, max(0, v)) * 255) for v in (r, g, b, a))), (max(0, x0), max(0, y0)))
    elif f[0] == 'P':
        x, y, w, h = map(float, f[2:6])
        pad = Image.open(os.path.join(here, ('controller-xbox.dds', 'controller-playstation.dds', 'chat-preview.dds')[int(f[1])])).convert('RGBA').resize((round(w * sx), round(h * sy)), Image.LANCZOS)
        im.alpha_composite(pad, (round(x * sx), round(y * sy)))
    elif f[0] == 'L':
        x, y, size, r, g, b, a = map(float, f[1:8])
        text = ' '.join(f[9:])
        px = size * sy
        font = ImageFont.truetype(FONT, max(4, px * 0.5 / 0.602))   # every letter half as wide as high
        d = ImageDraw.Draw(im)
        X = x * sx - (d.textlength(text, font=font) / 2 if f[8] == '1' else 0)
        d.text((X, y * sy + px * 0.12), text, font=font, fill=tuple(int(v * 255) for v in (r, g, b, a)))
im.convert('RGB').save(out, quality=88)
