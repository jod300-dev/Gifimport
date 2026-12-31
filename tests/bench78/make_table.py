# Tabla ANTES / DESPUES de los metodos 7 y 8 a partir de los volcados de run_bench.sh (formato: pares por linea separados por tabulador).
# Uso: python3 -I make_table.py <antes.txt> <despues.txt> <salida.md> <salida.csv>
import sys

def load(path):
    rows = {}
    for line in open(path, encoding="utf-8"):
        f = line.rstrip("\n").split("\t")
        if len(f) < 20 or not f[0].endswith(".gif"):
            continue
        g = f[0].split("/")[-1]; m = f[1]; b = f[2].split("=")[1]
        def num(prefix):
            for x in f:
                if x.startswith(prefix):
                    import re
                    mm = re.match(r"([-0-9.]+)", x.split("=")[1])
                    return float(mm.group(1)) if mm else None
            return None
        rows[(g, m, int(b))] = dict(psnr=num("PSNRavg="), boil=num("BOIL="), boilx=num("BOILx="), time=num("TIME="), clean=num("PSNRclean="), objs=f[6])
    return rows

NAMES = {
    "synth_scene.gif": "Escena (52 % se mueve)",
    "synth_photo.gif": "Foto con tramado (19 % se mueve)",
    "synth_dither.gif": "Personaje con dithering fuerte",
    "synth_noise.gif": "Escena quieta + grano temporal",
    "synth_noisemove.gif": "Grano + bola que cruza",
    "synth_pan.gif": "Panorama (todo se mueve)",
    "synth_flat.gif": "Dibujo plano",
    "test.gif": "test.gif (colores planos)",
    "rich.gif": "rich.gif (todo cambia)",
    "long.gif": "long.gif (60 frames, colores planos)",
    "corpus_base.gif": "corpus_base.gif",
    "tumblr.gif": "tumblr.gif (real, 800x600: dos personajes saltan)",
}
ORDER = ["synth_flat.gif", "long.gif", "test.gif", "synth_noise.gif", "synth_noisemove.gif", "synth_dither.gif", "synth_scene.gif", "synth_photo.gif", "corpus_base.gif", "tumblr.gif", "synth_pan.gif", "rich.gif"]

def fmt(v, nd=2, dash=True):
    if v is None:
        return "—" if dash else ""
    return f"{v:.{nd}f}"

def delta(a, b, nd=2, unit=""):
    if a is None or b is None:
        return ""
    d = b - a
    sign = "+" if d >= 0 else ""
    return f" ({sign}{d:.{nd}f}{unit})"

before, after = load(sys.argv[1]), load(sys.argv[2])
md, csv = [], ["gif,metodo,objetos,psnr_antes,psnr_despues,boil_antes,boil_despues,boilx_antes,boilx_despues,psnr_limpio_antes,psnr_limpio_despues,ms_antes,ms_despues"]
for m, mname in (("m7", "Metodo 7 (Geometrize)"), ("m8", "Metodo 8 (Hibrido)")):
    md.append(f"### {mname}\n")
    md.append("| GIF | Objetos | PSNR antes → despues | HERVOR antes → despues | Exceso de hervor antes → despues | PSNR vs imagen limpia antes → despues | Tiempo antes → despues |")
    md.append("|---|---|---|---|---|---|---|")
    for g in ORDER:
        for b in (1000, 2000):
            a, d = before.get((g, m, b)), after.get((g, m, b))
            if not a or not d:
                continue
            anyclean = a["clean"] is not None or d["clean"] is not None
            tdp = f"{100*(d['time']-a['time'])/a['time']:+.0f} %"
            md.append(f"| {NAMES.get(g, g)} | {b} | {fmt(a['psnr'])} → **{fmt(d['psnr'])}**{delta(a['psnr'], d['psnr'])} | {fmt(a['boil'],3)} → **{fmt(d['boil'],3)}** | {fmt(a['boilx'],3)} → **{fmt(d['boilx'],3)}** | "
                      f"{(fmt(a['clean']) + ' → **' + fmt(d['clean']) + '**' + delta(a['clean'], d['clean'])) if anyclean else '—'} | {a['time']:.0f} → **{d['time']:.0f} ms** ({tdp}) |")
            csv.append(f"{g},{m},{b},{a['psnr']},{d['psnr']},{a['boil']},{d['boil']},{a['boilx']},{d['boilx']},{a['clean'] or ''},{d['clean'] or ''},{a['time']:.0f},{d['time']:.0f}")
    md.append("")
open(sys.argv[3], "w", encoding="utf-8").write("\n".join(md))
open(sys.argv[4], "w", encoding="utf-8").write("\n".join(csv) + "\n")
print("\n".join(md))
