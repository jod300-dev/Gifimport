# Genera GIFs sinteticos deterministicos para el banco de los metodos 7 y 8 (tests/bench78.cpp).
# Cada uno reproduce un caso real: fondo quieto + personaje, foto con tramado de GIF, panorama, ruido temporal, grano + movimiento,
# dibujo plano, personaje con dithering. Los *_clean.gif son la referencia sin ruido (para PSNRclean).
# Uso: python3 tests/gen_bench_gifs.py [dir de salida]   (necesita Pillow)
import math, os, random, sys
from PIL import Image, ImageDraw, ImageFilter

OUT = sys.argv[1] if len(sys.argv) > 1 else "/tmp/bench78/gifs"
os.makedirs(OUT, exist_ok=True)
W, H = 320, 240


def smooth_noise(w, h, scale, seed):
    rnd = random.Random(seed)
    small = Image.new("L", (max(2, w // scale), max(2, h // scale)))
    small.putdata([rnd.randint(0, 255) for _ in range(small.width * small.height)])
    return small.resize((w, h), Image.BICUBIC).filter(ImageFilter.GaussianBlur(scale / 3))


def base_scene(w, h):
    """Fondo tipo 'foto': suma de manchas suaves en tres planos de color."""
    planes = []
    for k, s in enumerate((40, 18, 6)):
        n = smooth_noise(w, h, s, 100 + k)
        planes.append(n)
    r = Image.merge("L", [planes[0]])
    g = planes[1]
    b = planes[2]
    img = Image.merge("RGB", (r.point(lambda v: int(60 + v * 0.7)), g.point(lambda v: int(40 + v * 0.6)), b.point(lambda v: int(90 + v * 0.55))))
    d = ImageDraw.Draw(img)
    for (x, y, rr, col) in [(70, 150, 60, (150, 70, 40)), (240, 90, 45, (50, 120, 150)), (180, 190, 35, (200, 180, 60))]:
        for k in range(rr, 0, -1):
            t = k / rr
            c = tuple(int(col[i] * (0.75 + 0.25 * t)) for i in range(3))
            d.ellipse([x - k, y - k, x + k, y + k], fill=c)
    return img


def sphere(d, x, y, rr, col):
    for k in range(rr, 0, -1):
        t = k / rr
        c = tuple(min(255, int(col[i] * (0.35 + 0.65 * (1 - t) + 0.25))) for i in range(3))
        d.ellipse([x - k, y - k, x + k, y + k], fill=c)


def star(d, cx, cy, ro, ri, ang, col):
    pts = []
    for i in range(10):
        a = ang + i * math.pi / 5
        r = ro if i % 2 == 0 else ri
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    d.polygon(pts, fill=col, outline=(20, 20, 30))


def save(frames, name, ms=100):
    frames[0].save(os.path.join(OUT, name), save_all=True, append_images=frames[1:], duration=ms, loop=0, optimize=False)
    print("ok", name, frames[0].size, len(frames), "frames")


# 1) Escena: fondo quieto tipo foto + esfera que bota + estrella que gira (se mueve ~25 %)
fr = []
for i in range(24):
    img = base_scene(W, H).convert("RGB")
    d = ImageDraw.Draw(img)
    t = i / 24 * 2 * math.pi
    sphere(d, int(160 + 90 * math.sin(t)), int(120 + 70 * abs(math.cos(t))), 26, (230, 80, 60))
    star(d, int(80 + 160 * (i / 24)), 60, 34, 14, t * 2, (250, 210, 70))
    fr.append(img)
save(fr, "synth_scene.gif")

# 2) Foto con tramado de GIF (Floyd-Steinberg a 256 colores) + pelota pequena que cruza (se mueve ~4 %)
fr = []
for i in range(16):
    img = base_scene(W, H).convert("RGB")
    d = ImageDraw.Draw(img)
    sphere(d, int(20 + i * 18), int(200 - 60 * math.sin(i / 16 * 2 * math.pi)), 14, (240, 240, 240))
    q = img.quantize(colors=256, method=Image.MEDIANCUT, dither=Image.FLOYDSTEINBERG).convert("RGB")
    fr.append(q)
save(fr, "synth_photo.gif")

# 3) Panorama: TODO se mueve 4 px por frame (camino de frame completo)
tex = base_scene(W + 80, H)
fr = []
for i in range(16):
    fr.append(tex.crop((i * 5, 0, i * 5 + W, H)).copy())
save(fr, "synth_pan.gif")

# 4) Ruido temporal: escena quieta + ruido independiente en cada frame (lo ideal: objetos identicos, sin hervor)
base = base_scene(W, H).convert("RGB")
d = ImageDraw.Draw(base)
sphere(d, 160, 120, 40, (230, 80, 60))
fr = []
rnd = random.Random(7)
for i in range(16):
    n = Image.effect_noise((W, H), 28).convert("L")
    n = n.point(lambda v: v - 128)
    img = Image.merge("RGB", [base.getchannel(c).point(lambda v: v) for c in range(3)])
    px = base.load(); nx = n.load(); out = img.load()
    for y in range(H):
        for x in range(W):
            v = nx[x, y]
            out[x, y] = tuple(max(0, min(255, px[x, y][c] + v)) for c in range(3))
    fr.append(img.copy())
save(fr, "synth_noise.gif")
# referencia limpia: la misma escena sin grano (un pixel distinto en nivel por frame: PIL fusiona los frames identicos)
clean = []
for i in range(16):
    c = base.copy(); c.putpixel((i, 0), tuple(min(255, v + 1) for v in c.getpixel((i, 0)))); clean.append(c)
save(clean, "synth_noise_clean.gif")

# 4b) Ruido temporal + movimiento real: misma escena con grano y una bola que cruza (lo ideal: solo la bola cambia)
base = base_scene(W, H).convert("RGB")
fr = []
rnd = random.Random(11)
clean_nm = []
for i in range(16):
    img = base.copy(); d = ImageDraw.Draw(img)
    sphere(d, int(20 + i * 18), int(120 + 60 * math.sin(i / 16 * 2 * math.pi)), 22, (250, 250, 250))
    clean_nm.append(img.copy())
    px = img.load(); out = img.load()
    for y in range(H):
        for x in range(W):
            out[x, y] = tuple(max(0, min(255, int(px[x, y][c] + rnd.gauss(0, 14)))) for c in range(3))
    fr.append(img)
save(fr, "synth_noisemove.gif")
save(clean_nm, "synth_noisemove_clean.gif")

# 5) Dibujo plano: personaje de colores planos con contorno sobre fondo liso; brazos y ojos se mueven
fr = []
for i in range(20):
    img = Image.new("RGB", (256, 256), (120, 190, 230))
    d = ImageDraw.Draw(img)
    d.rectangle([0, 200, 256, 256], fill=(90, 170, 80))
    d.rectangle([0, 200, 256, 206], fill=(60, 120, 50))
    a = math.sin(i / 20 * 2 * math.pi) * 0.6
    d.ellipse([78, 60, 178, 160], fill=(250, 220, 120), outline=(40, 30, 20), width=4)        # cabeza
    d.ellipse([104, 100, 118, 114], fill=(30, 30, 30)); d.ellipse([138, 100, 152, 114], fill=(30, 30, 30))   # ojos
    if i % 10 == 9:
        d.rectangle([100, 104, 156, 110], fill=(250, 220, 120)); d.line([100, 106, 156, 106], fill=(30, 30, 30), width=3)   # parpadeo
    d.arc([110, 118, 146, 142], 10, 170, fill=(180, 60, 60), width=4)                          # boca
    d.rectangle([98, 160, 158, 205], fill=(220, 70, 90), outline=(40, 30, 20), width=4)         # cuerpo
    for side in (-1, 1):
        x0 = 128 + side * 30
        d.line([x0, 170, x0 + side * int(34 * math.cos(a)), 170 + int(34 * math.sin(abs(a)) + 10)], fill=(250, 220, 120), width=10)
    fr.append(img)
save(fr, "synth_flat.gif")

# 6) Personaje tipo pixel-art con dithering Bayer fuerte y ruido temporal leve (como los GIF de gif-makers online)
base = fr[0].copy().convert("RGB")
fr = []
rnd = random.Random(3)
bayer = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]
clean_frames = []
for i in range(20):
    a = math.sin((i + 1) / 20 * 2 * math.pi) * 0.6
    img = base.copy(); d = ImageDraw.Draw(img)
    d.rectangle([98, 160, 158, 205], fill=(220, 70, 90))
    for side in (-1, 1):
        x0 = 128 + side * 30
        d.line([x0, 170, x0 + side * int(34 * math.cos(a)), 170 + int(34 * math.sin(abs(a)) + 10)], fill=(250, 220, 120), width=10)
    clean = img.copy(); clean_frames.append(clean)
    px = img.load(); out = img.load()
    for y in range(256):
        for x in range(256):
            r, g, b = px[x, y]
            t = bayer[y % 4][x % 4] / 16.0 - 0.5
            n = rnd.randint(-6, 6)
            out[x, y] = tuple(max(0, min(255, int(c + t * 24 + n))) for c in (r, g, b))
    fr.append(img)
save(fr, "synth_dither.gif")
save(clean_frames, "synth_dither_clean.gif")                          # referencia limpia: el mismo dibujo sin tramado
