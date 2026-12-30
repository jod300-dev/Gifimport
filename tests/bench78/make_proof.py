# Pruebas visuales de los metodos 7 y 8: compone imagenes ANTES (motor v0.5.21) / DESPUES (motor parcheado) a partir de los
# volcados PPM de bench78 (t<i> = frame del GIF, r<i> = render, c<i> = referencia limpia) y mapas de hervor entre dos frames.
# Uso: python3 make_proof.py
import os, sys
from PIL import Image, ImageDraw, ImageFont
import numpy as np

OUT = sys.argv[1]
os.makedirs(OUT, exist_ok=True)

def load(p):
    return np.asarray(Image.open(p).convert("RGB"))

def font(sz):
    for f in ["/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf"]:
        if os.path.exists(f):
            return ImageFont.truetype(f, sz)
    return ImageFont.load_default()

def panel(d, i):
    return load(f"{d}/t{i}.ppm"), load(f"{d}/r{i}.ppm")

def boil(a, b):
    return np.abs(a.astype(int) - b.astype(int)).max(axis=2)

def magenta_frac(r):
    m = (r[..., 0] == 255) & (r[..., 1] == 0) & (r[..., 2] == 255)
    return m.mean()

def label(im, text, f):
    d = ImageDraw.Draw(im)
    d.rectangle([0, 0, im.width, f.size + 8], fill=(20, 20, 20))
    d.text((6, 4), text, fill=(255, 255, 255), font=f)
    return im

for case in sys.argv[2:]:
    name, rest = case.split("=")
    da, db, fa, fb, clean = rest.split(",")
    fa, fb, clean = int(fa), int(fb), int(clean)
    f = font(15)
    ta, ra = panel(da, fa); tb, rb = panel(db, fa)
    ca = load(f"{da}/r{fb}.ppm"); cb = load(f"{db}/r{fb}.ppm")
    ta2 = load(f"{da}/t{fb}.ppm"); tb2 = load(f"{db}/t{fb}.ppm")
    # ---- fila 1: GIF | ANTES | DESPUES | (limpia) ; fila 2: mapas de hervor |r_a - r_b| x4
    cols = [ta, ra, rb]
    titles = [f"GIF frame {fa}", f"ANTES 0.5.21 ({magenta_frac(ra)*100:.2f}% huecos)", f"DESPUES ({magenta_frac(rb)*100:.2f}% huecos)"]
    if clean and os.path.exists(f"{db}/c{fa}.ppm"):
        cols.append(load(f"{db}/c{fa}.ppm")); titles.append("referencia sin ruido")
    H, W = ta.shape[:2]
    gap = 8
    row1 = Image.new("RGB", (len(cols) * (W + gap) - gap, H + f.size + 8), (40, 40, 40))
    for k, (c, t) in enumerate(zip(cols, titles)):
        row1.paste(label(Image.fromarray(c.astype(np.uint8)), t, f), (k * (W + gap), 0))
    # hervor: pixeles donde el GIF no cambia entre fa y fb
    same = (np.abs(ta.astype(int) - ta2.astype(int)).max(axis=2) <= 12)
    ba, bb = boil(ra, ca), boil(rb, cb)
    def stat(b):
        return f"media {b[same].mean():.3f}  >8: {100*(b[same] > 8).mean():.2f}%"
    def heat(b):
        v = np.clip(b.astype(np.float32) * 4, 0, 255).astype(np.uint8)
        rgb = np.stack([v, v // 3, 255 - v], axis=2)
        rgb[~same] = (rgb[~same] * 0.35).astype(np.uint8)
        return rgb
    hm_a, hm_b = heat(ba), heat(bb)
    row2 = Image.new("RGB", (len(cols) * (W + gap) - gap, H + f.size + 8), (40, 40, 40))
    txt = [f"HERVOR ANTES: media {ba[same].mean():.2f}, >8: {100*(ba[same]>8).mean():.1f}%", f"HERVOR DESPUES: media {bb[same].mean():.2f}, >8: {100*(bb[same]>8).mean():.1f}%   (|frame {fa} - {fb}| x4, donde el GIF no cambia)"]
    ims = [hm_a, hm_b]
    for k in range(len(cols)):
        img = Image.fromarray(ims[k]) if k < len(ims) else Image.new("RGB", (W, H), (0, 0, 0))
        row2.paste(label(img, txt[k] if k < len(txt) else "", f), (k * (W + gap), 0))
    full = Image.new("RGB", (row1.width, row1.height + row2.height + gap), (40, 40, 40))
    full.paste(row1, (0, 0)); full.paste(row2, (0, row1.height + gap))
    full.save(f"{OUT}/{name}.png")
    print(f"{name}: antes boil {ba[same].mean():.3f} ({100*(ba[same]>8).mean():.2f}% >8) | despues {bb[same].mean():.3f} ({100*(bb[same]>8).mean():.2f}% >8) | sin cubrir antes {100*magenta_frac(ra):.3f}% despues {100*magenta_frac(rb):.3f}%")
