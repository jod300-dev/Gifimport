# GIF "adversariales" del tipo que engaño al detector: mucho movimiento sobre fondo limpio, parpadeo, flicker de paleta,
# nieve/lluvia (cambio incoherente pero NO grano) y grano+movimiento. Uso: gen_adversarial.py <dir salida>
import sys, os, numpy as np
from PIL import Image
out = sys.argv[1]; os.makedirs(out, exist_ok=True)
rng = np.random.default_rng(7)
W, H, T = 400, 300, 16
yy, xx = np.mgrid[0:H, 0:W].astype(float)

def bg_stars():
    b = np.zeros((H, W, 3)); b[..., 0] = 240 - 40 * yy / H; b[..., 1] = 120 + 60 * xx / W; b[..., 2] = 170
    for _ in range(40):                                  # estrellas fijas
        cx, cy, r = rng.integers(5, W - 5), rng.integers(5, H - 5), rng.integers(2, 6)
        m = (xx - cx) ** 2 + (yy - cy) ** 2 < r * r; b[m] = (255, 245, 235)
    return b

def character(b, cx, cy, s, skin=(250, 215, 190), hair=(120, 60, 40), dress=(200, 40, 90)):
    f = b.copy()
    def disc(x, y, r, col): m = (xx - x) ** 2 + (yy - y) ** 2 < r * r; f[m] = col
    disc(cx, cy + 2.2 * s, 1.6 * s, dress)                 # cuerpo
    disc(cx, cy, 2.0 * s, hair)                            # pelo
    disc(cx, cy + 0.25 * s, 1.5 * s, skin)                 # cara
    disc(cx - 0.6 * s, cy + 0.3 * s, 0.28 * s, (40, 30, 30)); disc(cx + 0.6 * s, cy + 0.3 * s, 0.28 * s, (40, 30, 30))   # ojos
    disc(cx - 0.6 * s, cy + 0.22 * s, 0.1 * s, (255, 255, 255)); disc(cx + 0.6 * s, cy + 0.22 * s, 0.1 * s, (255, 255, 255))
    disc(cx - 1.0 * s, cy + 0.7 * s, 0.25 * s, (240, 150, 150)); disc(cx + 1.0 * s, cy + 0.7 * s, 0.25 * s, (240, 150, 150))  # mejillas
    return f

def save(name, frames, pal=255, per_frame_pal=False):
    ims = []
    for f in frames:
        im = Image.fromarray(np.clip(f, 0, 255).astype(np.uint8))
        if per_frame_pal: im = im.quantize(colors=64, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).convert('RGB')
        ims.append(im)
    ims[0].save(os.path.join(out, name + '.gif'), save_all=True, append_images=ims[1:], duration=100, loop=0, optimize=False)
    print(name, len(frames), 'frames')

base = bg_stars()
# 1 personajes grandes que saltan (como el GIF del usuario): ocupan la mayor parte de la imagen
fr = []
for t in range(T):
    b = base.copy(); ph = 2 * np.pi * t / T
    fr.append(character(character(b, 110, 95 + 28 * np.sin(ph), 34), 290, 95 + 28 * np.cos(ph), 34))
save('adv_bigmove', fr)
# 2 lo mismo pero con paleta distinta en cada frame (flicker de cuantizacion) y sin dither
save('adv_palette', fr, per_frame_pal=True)
# 3 estrellas que titilan de forma incoherente + personaje quieto
fr = []
for t in range(T):
    f = character(base, 200, 150, 30); nz = rng.random((H, W)) < 0.004; f[nz] += rng.uniform(-60, 60, size=(nz.sum(), 3)); fr.append(f)
save('adv_twinkle', fr)
# 4 nieve densa (copos de 2-3 px) sobre la escena quieta
flakes = [(rng.integers(0, W), rng.integers(0, H), rng.uniform(6, 12), rng.integers(1, 3)) for _ in range(900)]
fr = []
for t in range(T):
    f = character(base, 200, 150, 30)
    for (x, y, v, r) in flakes:
        cx = int(x + 10 * np.sin(t / 3 + x)) % W; cy = int(y + v * t * 3) % H
        m = (xx - cx) ** 2 + (yy - cy) ** 2 < r * r; f[m] = (255, 255, 255)
    fr.append(f)
save('adv_snow', fr)
# 5 lluvia (lineas finas) sobre toda la escena
fr = []
for t in range(T):
    f = character(base, 200, 150, 30)
    for k in range(160):
        x = int(rng.integers(0, W)); y = int(rng.integers(-40, H)); f[max(0, y):min(H, y + 12), x] = (190, 210, 240)
    fr.append(f)
save('adv_rain', fr)
# 6 grano + personajes que saltan (si debe filtrarse el grano, y el movimiento conservarse)
fr = []
for t in range(T):
    b = base.copy(); ph = 2 * np.pi * t / T
    f = character(character(b, 110, 95 + 28 * np.sin(ph), 34), 290, 95 + 28 * np.cos(ph), 34)
    f += rng.normal(0, 6.0, size=f.shape); fr.append(f)
save('adv_grainmove', fr)
