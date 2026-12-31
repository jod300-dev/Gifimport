# Compara el render de varios motores para un mismo frame (imagen fija con PSNR) o para todos los frames (GIF animado).
# Uso: python3 -I make_compare.py <salida.png|gif> <paso de frames> <titulo>=<dir de volcados> ...   (el primer par es el GIF: se usa t<i>; el resto son renders r<i>)
# Si la salida es .gif se recorren todos los frames con el paso dado; si es .png solo el frame indicado con FRAME=<n> (por defecto 0).
import os, sys, numpy as np
from PIL import Image, ImageDraw, ImageFont
out, step = sys.argv[1], int(sys.argv[2]); panels = [a.split("=", 1) for a in sys.argv[3:]]
def load(p): return np.asarray(Image.open(p).convert("RGB"))
def font(sz):
    for f in ["/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/truetype/DejaVuSans.ttf"]:
        if os.path.exists(f): return ImageFont.truetype(f, sz)
    return ImageFont.load_default()
def psnr(a, b):
    mse = np.mean((a.astype(np.float64) - b.astype(np.float64)) ** 2); return 99.0 if mse < 1e-6 else 10 * np.log10(255 * 255 / mse)
def label(im, text, f, color=(255, 255, 255)):
    d = ImageDraw.Draw(im); d.rectangle([0, 0, im.width, f.size + 8], fill=(20, 20, 20)); d.text((6, 4), text, fill=color, font=f); return im
d0 = panels[0][1]; frames = sorted(int(p[1:-4]) for p in os.listdir(d0) if p.startswith("t") and p.endswith(".ppm"))
f = font(15); gap = 8
def compose(i, anim):
    cols = []; t = load(f"{d0}/t{i}.ppm"); cols.append((label(Image.fromarray(t), f"GIF frame {i}" + ("  (original)" if not anim else ""), f)))
    for title, d in panels[1:]:
        r = load(f"{d}/r{i}.ppm"); mag = float(((r[..., 0] == 255) & (r[..., 1] == 0) & (r[..., 2] == 255)).mean())
        txt = f"{title}  PSNR {psnr(t, r):.2f} dB" + (f"  huecos {100*mag:.2f}%" if mag > 0 else "")
        cols.append(label(Image.fromarray(r), txt, f, (255, 120, 120) if mag > 0 else (255, 255, 255)))
    W, H = cols[0].size; row = Image.new("RGB", (len(cols) * (W + gap) - gap, H), (40, 40, 40))
    for k, c in enumerate(cols): row.paste(c, (k * (W + gap), 0))
    return row
if out.lower().endswith(".gif"):
    ims = [compose(i, True) for i in frames[::step]]; ims[0].save(out, save_all=True, append_images=ims[1:], duration=100 * step, loop=0)
    print(f"{out}: {len(ims)} frames de {len(frames)}")
else:
    i = int(os.environ.get("FRAME", "0")); compose(i, False).save(out); print(f"{out}: frame {i}")
