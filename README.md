# GIF Importer (mod de Geode) — BETA

Basado en el motor del *Image Exporter*. Convierte un GIF animado en objetos de GD + triggers que lo reproducen en bucle.

## Como funciona (N frames)
| Grupo | Contenido |
|---|---|
| `G_i` | objetos del frame *i* |
| `F_i` | 2 Alpha: mostrar `G_i` (1) y ocultar `G_{i-1}` (0) |
| `L`   | Spawn(`F_i`, retardo `t_i`) para cada frame + Spawn(`L`, retardo = duracion total) → **bucle infinito** |
| `I`   | Alpha(`G_i`, 0) para i ≥ 1 (ocultar al empezar) |

Mas 2 Spawn de posicion en x = -30 (lanzan `L` e `I`). Total: **4N + 2 triggers** y **2N + 2 grupos**. Los grupos se asignan por encima del mas alto que use el nivel.

## Metodos 7 y 8 (v0.5.25): resolucion de trabajo y comparacion con gdart
* **"Resolucion interna maxima" manda**: la imagen de trabajo de los metodos 7 y 8 llega hasta donde diga ese ajuste (antes habia
  ademas un tope interno de 512 px) y su valor por defecto pasa de 384 a 512. A la resolucion real del GIF, con los mismos objetos,
  mas fino siempre gana: 800x600 a 2200 objetos pasa de 19,5 dB (384) a 21,7 (512) y 26,0 (800); 500x281 pasa de 27,9 a 32,4.
  En GIF de 600-800 px de ancho, para el maximo detalle pon el ajuste al ancho del GIF (cuesta x2,3 de tiempo frente a 384).
* **El informe del mod da el PSNR a la resolucion real del GIF** (lo que se ve) y, entre parentesis, el del raster de trabajo.
* **Fondo fijo tambien con mucho movimiento**: hasta ahora se descartaba cuando mas de la mitad de la imagen cambiaba frente al
  fondo, y entonces el fondo quieto hervia. Ahora el umbral es 0,30 en vez de 0,50 (GIF de 800x600 con dos personajes saltando:
  +0,8 dB y un 34 % menos de hervor).
* Frente a **gdart** (zeronvi), con el mismo numero de objetos y medidos a la resolucion real, los metodos 7 y 8 dan mas calidad
  en los cuatro GIF de anime probados (de +2,8 a +11,4 dB) y calculan entre 5 y 50 veces mas rapido; gdart trabaja los GIF como
  maximo a 256 px de ancho. Herramienta: `tests/bench78/compare_gdart.cpp`.

## Metodos 7 y 8 con fondo fijo (v0.5.23): sin ruido, sin hervor y mas nitidos en el mismo tiempo
Con los ajustes por defecto ("Sin hervor" + "Fondo fijo"), si el fondo del GIF no se mueve:

| Capa | Contenido |
|---|---|
| `fija` | fondo quieto (moda temporal de los frames), trazado **una sola vez** con 2 x objetos de un frame, siempre visible, debajo de todo |
| `G_i` | por frame: **solo lo que cambia** respecto al fondo; lo que coincide ni se toca (identico en todos los frames = no hierve) |

* **GIF con grano o tramado** (video convertido, gif-makers online): el mod mide el ruido una vez por GIF (`stable78.hpp::analyzeNoise`) y,
  si de verdad hay grano, deja de contar el grano como "cambio": ventana 7x7, tolerancia proporcional al grano de cada zona, motas aisladas
  descartadas. El fondo se promedia en el tiempo y se limpia con un filtro bilateral solo si hace falta (`denoise.hpp`). Resultado: el frame
  quieto se queda **sin objetos** (hervor 0) en vez de perseguir el ruido frame a frame.
  El grano se mide **solo en los pixeles que no se mueven** y ademas tiene que cambiar en cada frame, sin estructura espacial y en todos
  los pixeles a la vez: un GIF con personajes grandes moviendose sobre un fondo limpio (v0.5.22 lo confundia con grano y salia lavado),
  o con nieve, lluvia o confeti, NO se filtra y se trata como cualquier GIF limpio.
* **Salida anticipada** (`Geo::setEarlyExit`): cuando lo que queda por corregir ya es despreciable, la busqueda termina. En dibujos planos
  y GIFs con poco movimiento recorta el tiempo de calculo a la mitad o menos; en el resto no cambia nada (y los "retoques" de menos de
  1 nivel, que solo hacian ruido en el simulador de GD, ya no se colocan).
* **Sin huecos**: `capLayers` solo quita una forma de la que ningun pixel depende (antes borraba todas las de z > 64 y abria agujeros
  en el contorno), y las formas de la busqueda ya no sobresalen del lienzo (antes `confineShapes` las encogia y dejaba pixeles al aire).
* **Metodo 8 vuelve a ser hibrido**: primero prueba una base de bloques BSP; si ya es casi perfecta (colores planos, logos) la usa tal cual
  y se salta la busqueda (en un dibujo plano tarda ~3x menos). El 7 es solo rectangulos girados. En contenido con textura dan lo mismo.
* Banco: `tests/bench78.cpp` (PSNR, hervor = cuanto cambia el render donde el GIF no cambia, tiempo), `tests/gen_bench_gifs.py` (GIFs
  sinteticos con referencia limpia: grano, tramado, dibujo plano, foto, panoramica) y `tests/gen_adversarial.py` (GIF que NO deben
  tomarse por ruidosos: personajes grandes que saltan, flicker de paleta, titileo, nieve, lluvia).

## Metodo 18: Capas (fondo + rests + parches)
Reproduce el mecanismo del mod *GIF to GD*: en vez de dibujar cada frame entero, la animacion se descompone en capas que casi no cambian.

| Capa | Contenido |
|---|---|
| `still` | partes quietas del GIF (mediana temporal), trazadas **una sola vez**, siempre visibles (sin grupo ni trigger) |
| `rest_k` | poses de reposo (medoides de K grupos de frames): solo lo que difiere del still. K se elige solo (y un rest solo se crea si compensa) |
| `patch_i` | por frame: solo lo que difiere de `still + rest` ya renderizados (**lazo cerrado**: el error de una capa lo corrige la siguiente) |

* Los triggers son los mismos (Alpha + Spawn en bucle): `F_i` muestra `patch_i` y oculta el anterior; el rest solo cambia cuando hace falta; `I` oculta lo que no se ve en el frame 0.
* **Objetos por frame x frames = total** que se reparte entre las capas (igual que los otros metodos, asi se comparan a igualdad de objetos). El reparto sigue densidad ~ (frames en que se ve la capa)^0,3: el fondo recibe mucho mas que un parche.
* **Cada capa = base BSP + rectangulos rotados** colocados por busqueda guiada por el error *directamente sobre lo que ya se ve* (clase `Geo` del metodo 7/8, sin modificarla); luego se recolorea cada forma con lo visible, se quitan las tapadas y ese presupuesto se reinvierte. Contornos y diagonales cuestan 1 objeto por trazo en vez de decenas de bloques. Solo con GIF sin transparencia (con transparencia se usa solo BSP).
* **Reutilizacion de parches**: un frame casi igual a otro (mismo rest) muestra el mismo parche (0 objetos extra; pausas, duplicados, idas y vueltas). Ese presupuesto se reparte entre el resto.
* **z-order compacto**: el z de cada capa se reduce a la profundidad real de solapamiento (decenas de valores, no miles); mismo resultado visual.
* **Colores en canales (sin HSV)** = check **"Canales (sin HSV)"** de la ventana (junto a *Escala de grises*), **apagado por defecto: el color va por HSV en los 19 metodos**. Encendido, vale para **todos los metodos (1-19)**: los colores del GIF se cuantizan a una paleta comun (corte mediano ponderado por area + Lloyd; *Colores de la paleta* en ajustes, 128 por defecto) y cada objeto lleva solo `21,<canal>`, sin claves HSV. El color de cada canal lo fija un **Color trigger** (id 899) colocado al inicio del nivel (x <= -30). **El canal 1 nunca se usa** y los canales empiezan **siempre por el 2** (`2 .. 1+colores`). Los estilos de tinta (metodos de tinta/boceto) tambien pasan a canales normales (negro y blanco = 2 canales). Codigo: `src/engine/chanframes.hpp`; prueba: `tests/chan_test.cpp`.
* Ajustes propios (seccion "Capas"): *Umbral de cambio*, *Quitar ruido del GIF*, *Rectangulos rotados*, *Reutilizar parches (%)*, *Colores de la paleta (modo canales)*.
* Se calcula entero en la vista previa y **Colocar lo reutiliza** (instantaneo). El estado muestra objetos totales, rests y PSNR medio.
* Limitacion: un parche no puede borrar lo que hay debajo; si un pixel pasa de opaco a transparente en un frame, ese cambio no se refleja.
* Codigo nuevo: `src/engine/layered.hpp` (el resto del motor no cambia). Prueba: `tests/layered_test.cpp`.

## Metodo 19: Arbol de deltas (prediccion)
Generaliza el metodo 18: en vez de K rests fijos, **cada frame se predice del frame mas parecido** (arbol de expansion minima sobre el area que cambia entre pares de frames; la raiz es el fondo).

* Un frame solo pinta una **delta**: lo que difiere del composite *real* (en lazo cerrado, incluido el error de aproximacion) de su padre. Lo que se ve en el frame i es el camino `fondo -> ... -> padre -> i`; las deltas se apilan (z creciente) y solo se ocultan al cambiar de rama (triggers Alpha por la diferencia entre caminos consecutivos).
* Medicion previa: el arbol solo necesita pintar ~15-25 % del area que habria que pintar comparando cada frame con el fondo.
* **Dos pasadas**: una rapida con BSP mide las areas reales de cada delta (un hijo tambien corrige el error de su padre, asi que no basta con diferencias entre frames verdaderos) y luego el trazado final reparte el presupuesto (densidad ~ (frames que ven la capa)^0,3) segun esas areas.
* Reutiliza todo lo del 18: capas = BSP + rectangulos rotados, colores en canales (sin HSV, canal 1 libre), z-order compacto y reutilizacion de frames casi identicos (delta vacia = cero objetos).
* Con transparencia una delta no puede borrar lo del padre: en ese caso cada frame va directamente sobre el fondo.
* Resultado en el GIF de prueba (34 frames, ~10k objetos): metodo actual 20.4 dB, metodo 18 22.9 dB, **metodo 19 23.2 dB** (peor frame 22.2 vs 21.7). Codigo: `src/engine/deltatree.hpp`.

## Metodos 20-29 (capas LSA) y metodo 26
Una animacion = un conjunto de capas y, por frame, el subconjunto visible (`engine/lsa*.hpp`). 20 Vidas | 21 Teselas | 22 Keyframes + residuos | 23 Optimizador | 24 Reparto RD | 25 Fondo + regiones | **26 Colores (Color triggers)** | 27 Vidas + optimizador | 28 Auto | 29 Cuadtree temporal.

* **26 (teselado espacio-temporal, v0.5.6)**: rectangulos fijos que tapizan la imagen (BSP con el error medido en todos los frames), agrupados en K canales de color cuyo color cambia por frame con Color triggers. Sin solapes; colores = media por minimos cuadrados. Codigo: `src/engine/lsa_stt.hpp`.
* **Duracion de calculo (18-29)**: ajuste Rapido/Normal/Alto/Maximo. Normal = comportamiento de la 0.5.5 (mismo resultado, ahora mas rapido).
* **Canales (sin HSV)** en 20-29: un Color trigger por canal de la paleta (como 18/19); el 26 usa sus propios canales.
* Banco: `tests/bench_lsa.cpp` (tiempo + PSNR + hash). Si el hash no cambia, la optimizacion no cambia la calidad.

## Informe de diagnostico
Ajuste `save-report`: al colocar guarda `informe.txt`, `cadena.txt`, `objetos.tsv`, `triggers.tsv`, `comparacion.png` y `detalle.png` en `diagnostics/` (carpeta de guardado del mod). Codigo: `engine/diag.hpp`; prueba: `tests/report_test.cpp`.

## Toggle en vez de Alpha (ajuste `use-toggles`)
Por defecto los frames se muestran/ocultan con **Alpha triggers** (opacidad 1/0). Con el ajuste activado se usan **Toggle triggers** (id 1049, clave 56 = activar grupo): los frames ocultos quedan desactivados en vez de dibujarse con opacidad 0, lo que reduce la carga al jugar.
La logica es identica (Alpha y Toggle son absolutos): solo cambia el id del trigger y la clave del valor (`51,<grupo>,35,<0|1>,10,0` -> `51,<grupo>,56,<0|1>`). Un unico punto de emision: `detail::addAlpha` (`gifanim.hpp`). Prueba: `tests/toggle_test.cpp`. El Patron de calibracion tambien usa el ajuste.

## Anti-lag por partes y anti-kick (ajustes `anti-lag` y `anti-kick`)
Los mismos ajustes que el Video Importer, para **todos los metodos** (1-17, 17 con canales, 18, 19 y 20-29). Ambos vienen apagados: con los dos apagados la cadena sale **byte a byte igual** que en la v0.5.12 (comprobado con las 28 cadenas Alpha y Toggle de la prueba).

**Anti-lag** (`anti-lag`). Cada grupo de objetos que se muestra y oculta (frame, rest, parche, capa...) se agrupa en **partes** de ~`lag-chunk-objects` objetos (25000 por defecto) (reparto exacto en K = objetos / `lag-chunk-objects` partes lo mas parejas posible, sin partir nunca un frame; con bucles de menos de ~1,6 s la entrada y la salida se acortan solas; los objetos que se ven todo el bucle no se pueden alejar y no cuentan en las partes: el mensaje final los indica), en el orden en que empiezan a verse. Solo las partes que se ven ahora (o dentro de `lag-lead` s) estan cerca de la camara; las demas esperan **lejos en X** (`lag-far`, opcionalmente cada parte a distinta distancia con `lag-spread`, `lag-far-step` y `lag-far-max`). Todos los objetos de una parte llevan ademas un grupo propio `C`; hay dos grupos mas por parte con un **Move instantaneo** cada uno (entrada `-D` / salida `+D`), que lanza el Spawn del bucle en su instante: la entrada `lag-lead` s ANTES de que se vea el primer frame de la parte y la salida 0,15 s DESPUES de que se oculte el ultimo. Coste: 3 grupos por parte y, por parte, 2 Move + un Spawn por entrada/salida. Los pasos de frames y su segunda ejecucion de autocorreccion no se tocan (los Move viven en grupos aparte, asi que solo se ejecutan una vez por vuelta).
- Una parte puede verse en varias rachas separadas: entra y sale una vez por racha (Move siempre en parejas, sin deriva). Las rachas separadas por menos de `lead + 0,2` s se unen. Un grupo que se ve en TODOS los frames (fondo, base del metodo 18, capas siempre visibles de los LSA) y una parte que se ve >92 % del bucle no se mueven.
- Los grupos que esperan lejos se emiten ya desplazados (en el editor no se ven junto a la imagen). Las partes que ya estan cerca al empezar la vuelta (se vieron al final de la anterior) se colocan en el origen.
- Limites que salen de como funciona cada metodo: en el **19 (arbol)** cada capa sigue visible hasta el final de su rama, asi que al final del bucle se ven todas a la vez y hay poco que alejar; en el **26** (ciclos de color) no hay capas que alejar y el ajuste no hace nada (se avisa). El bucle ha de durar al menos 0,3 s (en bucles cortos la entrada y la salida anticipadas se acortan solas).
- Si un GIF no se puede repartir se avisa en el mensaje final (`anti-lag NO aplicado: ...`) y se coloca como siempre.

**Anti-kick** (`anti-kick`, `anti-kick-max-cell`, `anti-kick-height`). GD 2.2081 mira, al terminar de cargar el nivel, cuantos objetos hay en cada celda de 100x100 u segun su posicion inicial; si alguna pasa de 8000 (4000 con muchas celdas vacias) te saca del nivel. Con el check el mod simula las celdas (con los objetos de la cadena final y ~16 triggers por celda), **fuerza las partes anti-lag aunque `anti-lag` este apagado**, las reparte en una cuadricula X e Y (cada hueco con el ancho y alto de la imagen + media imagen de aire; altura maxima en `anti-kick-height`) y las hace mas pequenas (hasta 400 partes, minimo 250 objetos) hasta quedar bajo `anti-kick-max-cell` (1000 por defecto). Si no llega, avisa con una notificacion y en el mensaje final (celda mas llena, limite de GD y por que). Solo cambia la colocacion INICIAL: la animacion es la misma. Un grupo no se puede partir: un solo frame / capa mas denso que el limite, o un fondo que se ve todo el bucle, cuenta entero en su celda.

Presupuesto: el anti-lag reserva triggers del "Tope total de objetos" (`lagTriggerReserve`, ~4 por parte posible) y el mensaje final cuenta los reales (`LagInfo::extraTriggers` / `extraGroups`). Codigo: `engine/giflag.hpp` (planificador, celdas) y `detail::emitItems` / `emitLagTriggers` en `gifanim.hpp`, usados por `buildGifString`, `buildGifStringCh`, `buildLayeredString`, `buildTreeString` y `buildLsaString`. Prueba: `tests/lag_test.cpp`.

## Diagnostico de la interfaz (ajustes `ui-dump`, `ui-dump-auto`, `ui-dump-scene`)
Activa **Diagnostico de la interfaz** y aparece un boton **UI** en la ventana. Pulsalo con la ventana en el estado donde ves el fallo: guarda `ui-dumps/ui_FECHA_manual.txt` (carpeta de guardado del mod) y lo copia al portapapeles. Contiene cada nodo con sus propiedades literales, la caja en unidades de la ventana (X desde la izquierda, Y desde arriba, como `put(x, y)` en `init()`), textos, fuentes, estado de botones/checks/sliders, entorno, ajustes y comprobaciones automaticas (solapes, desbordes, botones tapados...). Pegalo en el chat en vez de describir el fallo o mandar capturas.
Codigo: `src/engine/uidump.hpp` (formato y comprobaciones, sin Geode), `src/ui/UiCollect.hpp` (recorre los nodos), `GifPopup::dumpUi`. Pruebas: `tests/uidump_test.cpp`, `tests/uicollect_test.cpp` (mock de cocos2d en `tests/mock/`).

## Ventana
Metodo (flechas, 17 de imagen + el 18 de capas + el 19 de arbol) · **Objetos por frame** (10–5000) · Lado largo · **Frames maximos** (2–300) · Escala de grises · GIF / Colocar / Ajustes.

## Compilar
Sube la carpeta a GitHub (el workflow `build.yml` compila Windows/macOS/iOS/Android y deja el `.geode` en "Build Output"), o local con `geode build`.

## Probar la logica sin Geode
```
g++ -O2 -std=c++20 -pthread -Iinclude -Isrc/engine tests/gif_test.cpp -o gif_test && ./gif_test tests/test.gif
```
Decodifica el GIF, convierte frames con varios metodos y **simula los triggers** comprobando que cada frame se muestra en su momento y que el bucle se repite.

## Probar el anti-lag y el anti-kick sin Geode
```
g++ -O2 -std=c++23 -pthread -Iinclude -Isrc/engine -Itests tests/lag_test.cpp -o lag_test && ./lag_test tests/long.gif [objetos/frame] [frames]
```
Para los 29 metodos (Alpha, y Toggle en una muestra de cada familia) construye la cadena con y sin anti-lag y SIMULA 4 vueltas con tres modelos de fallo (orden normal, desempates aleatorios, lag de 50 ms al reves): la imagen de cada frame sale igual (PSNR medio con diferencia < 0,3 dB), hay menos objetos cerca de la camara, los Move son parejas exactas (misma posicion de todos los objetos al empezar la vuelta 2 y la 4), los grupos de las partes no pisan a los de la animacion y las filas de triggers siguen validas. Con anti-kick mide, sobre la cadena final y de forma independiente, la celda de 100x100 u mas llena. `tests/gdsim.hpp` entiende ahora `Move` (id 901). `tests/long.gif` es un GIF sintetico de 6 s.

## Probar el metodo 18 sin Geode
```
g++ -O2 -std=c++20 -pthread -Iinclude -Isrc/engine tests/layered_test.cpp -o layered_test && ./layered_test tests/test.gif [maxFrames] [objetosPorFrame] ... [arbol 0|1] (ver cabecera del test)
```
Calcula las capas, genera la cadena de GD, **simula los triggers**, rasteriza los objetos visibles de cada frame (2 vueltas del bucle), mide el PSNR contra el GIF y lo compara con el metodo normal (BSP) con el mismo numero de objetos.

## Errores conocidos y como se evitan
Analisis de lo visto en el juego (preview limpio, pero astillas / frames "amalgamados" al colocar). Cada punto tiene prueba automatica en `tests/sanity_test.cpp` (comprobada contra el codigo anterior: detecta el fallo).

| Error | Causa | Arreglo |
|---|---|---|
| Astillas / halo alrededor de la imagen (metodos 7, 8, 9, 10, 12, 15, 16, 17, 18, 19) | Rectangulos girados que se salian del lienzo (hasta ~68 px). El preview los recortaba; GD **no**. | `Geo` ya no genera formas que sobresalgan (las alineadas a ejes se recortan) y `sanitizeResult` (`src/engine/sanitize.hpp`) confina **todo** resultado en `convert()`: unico punto de entrada de todos los metodos. |
| z-order con ~1000 valores distintos (metodos 7/8) | Un z por forma | Compactado a la profundidad real de solapamiento (16-20 valores). |
| Frames "amalgamados" en el editor | El editor no ejecuta triggers: todos los frames se ven apilados | El **frame 0 se dibuja encima** (z mayor): el editor muestra el frame 0 limpio. En el juego solo hay un frame visible a la vez, asi que no cambia nada. (En 18/19 el editor muestra las capas apiladas: es lo esperado.) |
| "Pido 3000 y sale como 1150" | El **Tope total de objetos** (40000 por defecto) recorta los objetos por frame en silencio | La ventana muestra el valor aplicado: `3000 (tope: 1176)`. Sube el tope en ajustes si lo necesitas. |

Notas: la calidad sube de forma continua con el presupuesto (medido de 500 a 4000 objetos/frame en todos los metodos): no hay valores "buenos" y "malos". Con *Lado largo* pequeno (p. ej. 210 u) los objetos miden <1 unidad: sube el lado largo si se ve borroso.

| Orden arbitrario entre formas con el mismo z | En GD las formas con el mismo z-order NO tienen orden garantizado (depende de como entran a pantalla). La compactacion anterior detectaba solapes por centros de pixel y dejaba 39-90 pares por frame (trazos finos) empatados | `compactZ` usa solape **geometrico exacto (SAT)**: ningun par solapado comparte z (0 empates; la prueba lo exige y falla con el codigo anterior). |
| Frames superpuestos / frame vacio si un trigger falla una vez | Un `hide` perdido deja dos frames visibles; un `show` perdido deja un hueco vacio | v0.5.4: cada paso F_i fija el estado completo (muestra el suyo, oculta los demas) y se lanza dos veces (t_i y +20 ms); ademas el grupo de inicio I se repite en cada vuelta. `tests/robust_test.cpp` lo comprueba con lag y triggers perdidos. |
| No saber si el fallo es de la conversion o de los triggers | — | Ajuste **Modo al colocar**: *Hoja de frames* (todos los frames lado a lado, objetos estaticos, sin triggers) o *Solo el frame 0*. |

Los triggers de arranque estan por defecto en x = -30: solo se ejecutan si juegas **desde el inicio del nivel**. Si pruebas con *Playtest desde la posicion del editor* o un Start Pos mas a la derecha, desactiva *Triggers de arranque en el inicio* para que queden junto a la imagen.

| Triggers pisados / frames "amalgamados" | Triggers de frames en cuadricula (v0.4.4) | **Dos filas, cada una hacia la derecha uno tras otro** (paso 30 u): **Alpha arriba, Spawn debajo**; los 2 Spawn de arranque apilados a la izquierda (x = -30). Ninguno comparte x con otro de su fila. Solo los Color triggers pueden ir apilados. La prueba lo exige. |

| Frames cortados / sin triggers con ~200k objetos | Limite de objetos del editor (200000 en GD 2.2): GD corta el final de la cadena y los triggers iban al final | Tope total = 200000 - 3000 - objetos del nivel; triggers PRIMERO en la cadena; si no cabe no se coloca nada. Colocacion por tandas y sin seleccion masiva (>8000). |

| Metodos 7 y 8 salian iguales | El 7 era BSP 6 % + rotados y el 8 BSP 15 % + rotados | 7 = Geometrize puro (fondo plano + girados); 8 = hibrido con 30 % de base BSP. |

| Metodos 7/8 (y 4/18/19) se ven como el BSP grueso en el juego (bloques planos, sin detalle) aunque el preview es bueno | **z-order 0 = "por defecto" en GD**: se dibuja encima de los z 1..N, asi la base (z=0) tapaba todos los rectangulos girados | Nunca se emite z = 0: todo z se desplaza +1 (`zShift`). La prueba falla si aparece un z <= 0. Confirmable con el patron de calibracion (fila 3, derecha). |

Regla para metodos futuros: pasar siempre por `convert()` (o llamar a `sanitizeResult`), y ejecutar `tests/sanity_test.cpp`.

## Patron de calibracion (diagnostico)
Ajuste **Modo al colocar -> Patron de calibracion**: al pulsar *Colocar* se colocan ~115 objetos de prueba (no usa el GIF) generados por el **mismo exportador** que el resto. Compara lo que ves con `calibracion_esperado.png`:

| Fila | Prueba | Si GD se ve distinto, significa que... |
|---|---|---|
| 1 | Orden por z-order: rojo y azul solapados en 6 casos (z 1/5, creado al reves, 1/30, 1/300, empate creado azul-rojo y rojo-azul) | el orden de dibujo no sigue al z-order (o hay un limite de z) |
| 2 | Franja 40x5 girada 0,30,60,90,120,150 sobre un cuadrado gris | el sentido/eje de giro o la escala no uniforme con rotacion difieren del modelo |
| 3 | Base gris + franja verde girada (creada antes/despues; franjas de 1 u, 0.5 u; 8 apiladas) | las formas de los metodos 7/8/18/19 se tapan entre si |
| 4 | Rayas negras de alto 6, 3, 1.5, 0.75, 0.4, 0.2 u | hay un tamano minimo visible: los trazos finos desaparecen |
| 5 | 60 tiras de 0.5 u: degradado continuo | GD redondea posiciones/escalas sub-unidad |
| 6 | Canales 2,3,4,5 (rojo, verde, azul, amarillo) por Color trigger, y los mismos colores en HSV | los colores de canal no se aplican en el editor |

## Banco de robustez (GIFs dificiles)
```
python3 tests/make_fuzz_gifs.py     # genera ./fuzz_gifs/*.gif (tamanos extremos, transparencia, disposal 1-3, retardos raros...)
g++ -O1 -g -fsanitize=address,undefined -std=c++20 -pthread -Iinclude -Isrc/engine -Itests tests/fuzz_gifs.cpp -o fuzz_gifs && ./fuzz_gifs fuzz_gifs/trans_sprite_d3.gif 300 40
```
Pasa el GIF por los 19 metodos (HSV y canales), simula el resultado y avisa de fallos, vacios o excepciones. En mono (9-17) solo comprueba que no falle ni salga vacio.

## Simulador de GD de punta a punta
```
g++ -O2 -std=c++20 -pthread -Iinclude -Isrc/engine -Itests tests/fullsim_test.cpp -o fullsim && ./fullsim tests/test.gif 6 600 12      # metodo 7, 600 obj/frame, 12 frames
```
Metodo 0..18 (17 = capas, 18 = arbol), objetos/frame, frames, canales (0/1), tope total. Genera la cadena EXACTA que iria a GD, la ejecuta con un modelo de GD y compara con el GIF.
Es un **modelo** (no GD real): lo que no puede comprobar esta en "NO verificado".

## NO verificado (importante)
* **"Estatica" en los ultimos frames / ultimo frame que desaparece / bucle entrecortado (modos 7 y 8).** El decodificador de GIF anterior (stb) comparte un fallo demostrado con disposal 3, y es la
  causa mas probable si tu GIF lo usa, pero NO he podido comprobarlo con tu GIF concreto. Si sigue pasando con la v0.5.4, usa "Patron de calibracion" y juega el nivel: si los 12 colores salen
  limpios, el bucle/triggers estan bien y el problema esta en los datos de ese GIF; si salen mezclados, es un problema de triggers/orden en GD y hace falta saber en que frame ocurre.

* **Frames "amalgamados" con muchos frames (>15-20) en el metodo plano.** No he podido reproducirlo: con tus Unnamed_10/11 mi modelo de GD da imagenes limpias, pero tu captura del plano
  se ve como si solo estuvieran las formas grandes (z bajo) de varios frames. Que GD pinte distinto de mi modelo (orden de z, desempates, clave 155 que GD anade al guardar) NO esta confirmado.
  La v0.5.2 mete bandas de z disjuntas por frame para que no dependa de esos desempates. Si sigue pasando, el dato que falta: ¿se ve asi solo en el editor o tambien al jugar?

* `src/ui` y `src/main.cpp` **no se han compilado ni probado en el juego** (v0.5.0: tambien la colocacion por tandas, `PlaceRunner`, y la lectura del limite de objetos con `m_objects->count()`) (incluidas las ramas nuevas del metodo 18; el motor `layered.hpp` si esta probado) (se escribieron contra el patron del Image Exporter). Puede pedir algun ajuste menor.
* Las claves de triggers (Alpha 1007: 51/35/10; Spawn 1268: 51/63/62/87; grupos 57) siguen el formato estandar de 2.2 pero no estan probadas en GD.
* El limite de 200000 objetos del editor de GD 2.2 esta tomado de memoria (no se pudo verificar sin acceso a internet); esta como constante `kEditorObjectLimit` en `gifanim.hpp`.
* Cada frame se convierte por separado (metodos 1-17): puede haber parpadeo entre frames. Los metodos 18 y 19 lo reducen mucho (fondo trazado una vez).
* Retardos < 0.03 s se suben a 0.03 s (ajustable).

## Herramienta: ver un .gmd sin abrir GD
`python3 tools/gmd_view.py nivel.gmd` resume el nivel (objetos por id, z-orders, ¿hay z=0?, orden de los triggers) y con `-o vista.png [--group N] [--zero-default 12]` dibuja los objetos 3092 del mod. Exporta el nivel desde GD (.gmd) y subelo para diagnosticar.

## Metodos 20-29 (capas LSA)
Todos comparten el mismo exportador (`src/engine/lsa_export.hpp`): la animacion es un conjunto de capas y, por frame, las capas visibles. Los pasos son Alpha absolutos
(idempotentes), se lanzan dos veces y reafirman los ultimos cambios, asi que un trigger perdido se repara solo.

| N | Nombre | Cuando gana |
|---|--------|-------------|
| 20 | Vidas de formas | movimientos lentos o pequenos (cada forma vive mientras valga) |
| 21 | Biblioteca de teselas | bucles, ping-pong, partes que se repiten |
| 22 | Keyframes + residuos | fondo casi fijo con cosas que se mueven (mitad de objetos) |
| 23 | Optimizador por forma | cuando manda la calidad y el GIF se mueve entero (lento) |
| 24 | Reparto RD + repetidos | frames repetidos o muy distintos en dificultad |
| 25 | Fondo + regiones | personaje/objeto sobre fondo fijo (el mejor ahorro) |
| 26 | Animacion por colores | destellos, brillos, ciclos de color sin movimiento |
| 27 | Vidas + optimizador | como 20 con mas calidad por objeto |
| 28 | Auto | no sabes cual usar: prueba varios y elige (lento) |
| 29 | Cuadtree temporal | zonas quietas grandes y movimiento localizado |

Pruebas: `python3 tests/gen_corpus.py && tests/run_corpus.sh corpus 250 res.txt 250 2 17 18 19 20 21 22 23 24 25 26 27 28` (repetir hasta completar; `corpus_test <gif> <metodo> <obj/frame> <maxFrames>` para uno).
