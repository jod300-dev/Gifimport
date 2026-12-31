#!/usr/bin/env bash
# Banco completo de los metodos 7 y 8 (presupuestos 1000 y 2000) sobre todos los GIF de prueba.
# Uso: run_bench.sh <salida.txt>   (entorno: THREADS, EXTRA_FLAGS para bench78)
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
BIN=${BIN:-/tmp/bench78/bench78}
OUT=${1:-/tmp/bench78/run.txt}
THREADS=${THREADS:-1}
TESTS="$ROOT/tests"
GIFS=/tmp/bench78/gifs
: > "$OUT"
run() { # gif clean
  local g=$1 clean=${2:-}
  for b in 1000 2000; do for m in 7 8; do
    if [ -n "$clean" ]; then CLEAN=$clean "$BIN" "$g" $m $b 300 $THREADS ${EXTRA_FLAGS:-} 2>/dev/null; else "$BIN" "$g" $m $b 300 $THREADS ${EXTRA_FLAGS:-} 2>/dev/null; fi
  done; done
}
{ for n in scene photo dither noise noisemove pan flat; do run "$GIFS/synth_$n.gif" "$GIFS/synth_${n}_clean.gif"; done
for n in test rich long corpus_base; do run "$TESTS/$n.gif"; done
[ -f "$GIFS/tumblr.gif" ] && run "$GIFS/tumblr.gif"; } >> "$OUT"
# tabla resumida
awk -F'\t' '{
  g=$1; sub(/.*\//,"",g); m=$2; split($3,b,"="); split($9,p,"="); split($11,s,"="); split($12,mm,"="); split($15,bo,"="); split($16,bx,"="); split($20,t,"=");
  c="-"; for(i=21;i<=NF;i++) if ($i ~ /^PSNRclean=/) { split($i,cc,"="); c=cc[2]; }
  printf "%-18s %s %s PSNR=%s RMSEs=%s RMSEm=%s BOIL=%s BOILx=%s TIME=%s PSNRclean=%s\n", g, m, b[2], p[2], s[2], mm[2], bo[2], bx[2], t[2], c;
}' "$OUT"
