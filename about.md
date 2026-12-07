# GIF Importer (beta)

Importa un **GIF animado** al editor de Geometry Dash. Cada frame se convierte en objetos (con el metodo que elijas) y se anima con **Alpha triggers (o Toggle triggers, con menos lag) + Spawn triggers**, en **bucle infinito**.

- Eliges **cuantos objetos usar por frame** y el **metodo de imagen** (17 metodos: cuadricula, quadtree, BSP, piramide, regiones, franjas, rectangulos rotados, hibrido y 9 estilos de tinta).
- Usa los **retardos reales del GIF** (con velocidad ajustable).
- Si el GIF tiene demasiados frames se reparten de forma uniforme conservando la duracion.

En el editor los frames se ven superpuestos: **juega el nivel** para ver la animacion. Guarda antes de importar (no se puede deshacer).
- Opcional (Ajustes): **anti-lag por partes** (solo ~25k objetos cerca de la camara; el resto espera lejos y entra con un Move) y **anti-kick** (evita que GD te expulse al cargar por demasiados objetos en una celda).
