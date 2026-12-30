#!/usr/bin/env bash
# Compila y ejecuta el banco de pruebas del mod (tests/*.cpp) contra un arbol de fuentes y resume OK/FALLO por prueba.
# Uso: run_mod_tests.sh <dir del mod> <dir de binarios> [solo-compilar]
# Las rutas de los GIF se pasan absolutas: los binarios se ejecutan desde un directorio aparte de las fuentes.
set -u
MOD=$(cd "$1" && pwd)
mkdir -p "$2"; OUT=$(cd "$2" && pwd)
BUILD_ONLY=${3:-}
CXX="g++ -O2 -std=c++20 -pthread -I$MOD/include -I$MOD/src/engine -I$MOD/src/ui -I$MOD/tests"
declare -A BIN
for t in sanity_test fullsim_test robust_test layered_test gif_test toggle_test lag_test chunk_test layout_test report_test corpus_test; do
  if [ ! -f "$MOD/tests/$t.cpp" ]; then echo "SKIP $t (no existe)"; continue; fi
  if $CXX "$MOD/tests/$t.cpp" -o "$OUT/$t" > "$OUT/$t.build.log" 2>&1; then BIN[$t]=$OUT/$t; else echo "COMPILE-FAIL $t: $(grep -m1 'error' "$OUT/$t.build.log")"; fi
done
[ -n "$BUILD_ONLY" ] && exit 0
T=$MOD/tests; G=$T/test.gif; R=$T/rich.gif; L=$T/long.gif; C=$T/corpus_base.gif
ok=0; bad=0
run() { # nombre comando...
  local name=$1; shift
  local log="$OUT/$name.log"
  if timeout 900 "$@" > "$log" 2>&1; then
    echo "OK    $name"; ok=$((ok+1))
  else
    rc=$?
    echo "FALLO $name (exit $rc) :: $(grep -m1 -i -e 'fail' -e 'error' -e 'fallo' -e 'assert' -e 'violat' "$log" | cut -c1-160)"
    bad=$((bad+1))
  fi
}
if [ -n "${BIN[sanity_test]:-}" ]; then run sanity bash -c "cd '$MOD/tests' && '${BIN[sanity_test]}' '$G'"; fi
if [ -n "${BIN[fullsim_test]:-}" ]; then
  for m in 6 7; do for b in 1000 2000; do for ch in 0 1; do
    run "fullsim_m$((m+1))_b${b}_c${ch}" "${BIN[fullsim_test]}" "$G" $m $b 12 $ch
  done; done; done
  run fullsim_rich_m7_2000 "${BIN[fullsim_test]}" "$R" 6 2000 16 0
  run fullsim_rich_m8_2000 "${BIN[fullsim_test]}" "$R" 7 2000 16 0
fi
if [ -n "${BIN[robust_test]:-}" ]; then
  for m in 6 7; do for g in "$G" "$R" "$L" "$C"; do
    n=$(basename "$g" .gif); run "robust_${n}_m$((m+1))" "${BIN[robust_test]}" "$g" $m 1000 12 3
  done; done
fi
if [ -n "${BIN[layered_test]:-}" ]; then run layered bash -c "cd '$MOD/tests' && '${BIN[layered_test]}' '$G'"; fi
if [ -n "${BIN[gif_test]:-}" ]; then run gif bash -c "cd '$MOD/tests' && '${BIN[gif_test]}' '$G'"; fi
for t in toggle lag chunk; do
  if [ -n "${BIN[${t}_test]:-}" ]; then run "$t" "${BIN[${t}_test]}" "$G" 1000 12; fi
done
if [ -n "${BIN[report_test]:-}" ]; then mkdir -p "$OUT/reports"; run report "${BIN[report_test]}" "$G" 6 "$OUT/reports" 300 12 0; fi
if [ -n "${BIN[layout_test]:-}" ]; then run layout bash -c "cd '$MOD/tests' && '${BIN[layout_test]}'"; fi
if [ -n "${BIN[corpus_test]:-}" ]; then
  run corpus_m7 "${BIN[corpus_test]}" "$G" 6 1000 100 2
  run corpus_m8 "${BIN[corpus_test]}" "$G" 7 1000 100 2
fi
echo "RESUMEN: $ok OK, $bad FALLOS"
