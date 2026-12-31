#!/usr/bin/env bash
# Volcados PPM (t<i> = frame del GIF, r<i> = render, c<i> = referencia limpia) para las pruebas visuales de los metodos 7 y 8.
# Uso: make_dumps.sh <dir salida>   (usa /tmp/bench78/bench78_orig = v0.5.21, bench78_broken = v0.5.22 retirada, bench78 = v0.5.23)
set -u
O=${1:-/tmp/bench78/proof}; G=/tmp/bench78/gifs; T=/home/z/projects/draft-c6c994aa-a086-4a1b-9204-4d709553a6a0/gdmod_src/gd-gif-importer/tests
rm -rf "$O"; mkdir -p "$O"
d() { # nombre motor gif metodo objetos [var=valor ...]
  local n=$1 e=$2 g=$3 m=$4 b=$5; shift 5; local tag=$(basename $e)
  mkdir -p "$O/${n}_$tag"; env "$@" "$e" "$g" $m $b 300 1 "$O/${n}_$tag" 2>/dev/null | tr '\t' '\n' | grep -E "^(PSNRavg|BOIL=|fixed)" | tr '\n' ' ' | sed "s/^/$n $tag: /"; echo
}
B=/tmp/bench78
d noise    $B/bench78_orig  $G/synth_noise.gif     7 1000 CLEAN=$G/synth_noise_clean.gif DUMPALL=1
d noise    $B/bench78       $G/synth_noise.gif     7 1000 CLEAN=$G/synth_noise_clean.gif DUMPALL=1
d noisemv  $B/bench78_orig  $G/synth_noisemove.gif 7 1000 CLEAN=$G/synth_noisemove_clean.gif
d noisemv  $B/bench78       $G/synth_noisemove.gif 7 1000 CLEAN=$G/synth_noisemove_clean.gif
d dither   $B/bench78_orig  $G/synth_dither.gif    7 1000 CLEAN=$G/synth_dither_clean.gif
d dither   $B/bench78       $G/synth_dither.gif    7 1000 CLEAN=$G/synth_dither_clean.gif
d flat     $B/bench78_orig  $G/synth_flat.gif      7 2000 DUMPALL=1
d flat     $B/bench78       $G/synth_flat.gif      7 2000 DUMPALL=1
d long     $B/bench78_orig  $T/long.gif            7 2000
d long     $B/bench78       $T/long.gif            7 2000
d scene    $B/bench78_orig  $G/synth_scene.gif     7 2000
d scene    $B/bench78       $G/synth_scene.gif     7 2000
d photo    $B/bench78_orig  $G/synth_photo.gif     7 2000
d photo    $B/bench78       $G/synth_photo.gif     7 2000
d tumblr   $B/bench78_orig  $G/tumblr.gif          7 2200 QUALITY=3 DUMPALL=1
d tumblr   $B/bench78_broken $G/tumblr.gif         7 2200 QUALITY=3 DUMPALL=1
d tumblr   $B/bench78       $G/tumblr.gif          7 2200 QUALITY=3 DUMPALL=1
d snow     $B/bench78_orig  $G/adv_snow.gif        7 1000 DUMPALL=1
d snow     $B/bench78       $G/adv_snow.gif        7 1000 DUMPALL=1
d bigmove  $B/bench78_orig  $G/adv_bigmove.gif     7 1000
d bigmove  $B/bench78       $G/adv_bigmove.gif     7 1000
