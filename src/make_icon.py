# Draws src/app.ico: a flat anvil with an orange block on it, on a dark rounded tile.
# Usage: python make_icon.py app.ico [preview.png]
import sys
from PIL import Image, ImageDraw
S = 1024
im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(im)
d.rounded_rectangle((48, 48, 976, 976), radius=220, fill=(36, 44, 56))
# anvil: one flat light-steel shape
steel = (206, 214, 224)
d.polygon([(150, 560), (330, 530), (874, 530), (874, 640), (720, 676), (690, 760),
           (820, 800), (820, 870), (330, 870), (330, 800), (460, 760), (430, 676), (320, 650)], fill=steel)
# block: isometric cube, three flat oranges
cx, r = 600, 200
cy = 548 - r
d.polygon([(cx, cy - r), (cx + r * .87, cy - r / 2), (cx, cy), (cx - r * .87, cy - r / 2)], fill=(255, 176, 72))
d.polygon([(cx - r * .87, cy - r / 2), (cx, cy), (cx, cy + r), (cx - r * .87, cy + r / 2)], fill=(240, 118, 40))
d.polygon([(cx + r * .87, cy - r / 2), (cx, cy), (cx, cy + r), (cx + r * .87, cy + r / 2)], fill=(204, 86, 30))
im.resize((256, 256), Image.LANCZOS).save(sys.argv[1], sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
if len(sys.argv) > 2:
    sheet = Image.new('RGBA', (256 + 64 + 48 + 32 + 16 + 80, 256), (235, 238, 242, 255))
    x = 0
    for s in (256, 64, 48, 32, 16):
        sheet.alpha_composite(im.resize((s, s), Image.LANCZOS), (x, (256 - s) // 2))
        x += s + 16
    sheet.save(sys.argv[2])
