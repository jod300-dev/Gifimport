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
