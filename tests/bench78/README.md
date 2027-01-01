# Banco de los metodos 7 y 8 (v0.5.23)

Desde la raiz del mod:

```
python3 tests/gen_bench_gifs.py /tmp/gifs                       # GIFs sinteticos (necesita Pillow); *_clean.gif = referencia sin ruido
python3 tests/gen_adversarial.py /tmp/gifs                      # GIF que NO deben filtrarse como ruido (personajes grandes, nieve, lluvia...)
g++ -O2 -std=c++20 -pthread -Iinclude -Isrc/engine tests/bench78.cpp -o /tmp/bench78
BIN=/tmp/bench78 GIFS=/tmp/gifs bash tests/bench78/run_bench.sh /tmp/antes.txt    # con el motor antiguo (otro binario compilado desde v0.5.21)
BIN=/tmp/bench78 GIFS=/tmp/gifs bash tests/bench78/run_bench.sh /tmp/despues.txt
python3 tests/bench78/make_table.py /tmp/antes.txt /tmp/despues.txt tabla.md resultados.csv
```

`run_mod_tests.sh <dir del mod> <dir de binarios>` compila y ejecuta todo `tests/*_test.cpp` y resume OK/FALLO (el mismo script sirve
para comparar la v0.5.21 con la v0.5.22). `make_proof.py` compone las imagenes ANTES/DESPUES a partir de los volcados PPM de `bench78`.

## Comparacion con gdart (`compare_gdart.cpp`)

Compila el nucleo de gdart (Converter/Shapes/PixelArt, que no dependen de Windows) y pasa los mismos GIF por los dos motores,
midiendo ambos a la resolucion real del GIF. gdart usa `_BitInt` (C++26, solo MSVC): `bitint_compat.hpp` es el sustituto para GCC
(hay que hacer una copia de `Converter.cpp` que lo use: `using Mask = BitIntN<256>;`, `using Bits = BitIntN<512>;`).

```
G=$(dir de gdart-main)/src; C=$(dir con la copia adaptada de Converter.cpp y bitint_compat.hpp)
g++ -std=c++2b -O2 -pthread -I$C -I$G -c $C/Converter.cpp -o gdart_Converter.o
for f in Shapes PixelArt; do g++ -std=c++2b -O2 -pthread -I$G -c $G/$f.cpp -o gdart_$f.o; done
g++ -std=c++2b -O2 -pthread -I$G -I$C -I../../src/engine -I../../include compare_gdart.cpp gdart_*.o -o compare_gdart
./compare_gdart <gif> ours 7 2200 4                 # metodos 7/8 (env QUALITY, RASTER)
./compare_gdart <gif> gdart 256 64 4 1 12000        # gdart: detail colors simplify shapes aim  (USE_SHOWN=1 para medir sus formas con su propia vista previa)
```

Salida: motor, ajuste, frames, raster, objetos por frame (los visibles a la vez: fondo fijo + los del frame), PSNR a la resolucion
real del GIF, PSNR al raster y tiempo. `DUMP=<dir>` vuelca `t<i>.ppm` (GIF) y `r<i>.ppm` (render) a resolucion real.
