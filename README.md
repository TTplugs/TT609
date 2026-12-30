# TT609 · LV2 para S2400

Compresor y limitador estéreo con recuperación automática de dos tiempos, mezcla seca directa y transiciones suaves de activación.

[Panel y prueba de escucha](docs/TT609.md) · [Mediciones R1](docs/TT609-resultados.txt)

> La respuesta dinámica ha cambiado. Prueba los ajustes guardados en una copia del proyecto.

## Compilación e instalación

En Linux ARM64 con GNU Make, GCC, G++, pkg-config y las cabeceras de desarrollo LV2, ejecuta desde una copia limpia del repositorio

```sh
make -j1 all
```

Las carpetas `.lv2` se encuentran en la raíz del proyecto. Copia al directorio de plugins de la tarjeta la carpeta de cada plugin que quieras probar con su biblioteca `.so`, `manifest.ttl` y el otro archivo `.ttl`. Guarda la versión anterior fuera de la ruta de búsqueda para evitar duplicar la URI. Vuelve a escanear los plugins y empieza con el volumen bajo.

## Comprobaciones

Los binarios ARM64 de R1 se probaron en QEMU a 44,1 y 48 kHz. Las guías recogen los ajustes de escucha y las mediciones. Queda por comprobar el panel, el sonido y el consumo de CPU en la S2400 física.

## Starting Presets (Manual)

- Bus Glue A:
  - `comp_ratio_mode=1`, `comp_attack_mode=0`, `comp_release_mode=2`
  - `comp_threshold_dbu=-10`, `comp_makeup_db=2`
  - `limit_attack_mode=0`, `limit_release_mode=2`, `limit_threshold_dbu=10`
- Punch B:
  - `comp_ratio_mode=2`, `comp_attack_mode=1`, `comp_release_mode=1`
  - `comp_threshold_dbu=-12`, `comp_makeup_db=4`
  - `limit_attack_mode=1`, `limit_release_mode=1`, `limit_threshold_dbu=8`
- Dense C:
  - `comp_ratio_mode=4`, `comp_attack_mode=1`, `comp_release_mode=5`
  - `comp_threshold_dbu=-16`, `comp_makeup_db=6`
  - `limit_attack_mode=1`, `limit_release_mode=4`, `limit_threshold_dbu=6`

[README de la versión anterior](https://github.com/TTplugs/TT609/blob/e67a02eb016c61a066db285b9e12f3bbf5c52ef7/README.md)
