<p align="center"><img src="logo/usuario/neofx-v2.png" alt="NeoFX" width="520"></p>

<p align="center"><b>Plugins gratuitos, ligeros y fáciles para OBS Studio.</b><br>Pensados para quien empieza en el streaming y juega y emite en el mismo PC.</p>

<p align="center"><a href="https://github.com/piradev-py/neofx/releases/latest"><b>⬇️ Descargar el instalador</b></a></p>

*English: free, lightweight and beginner-friendly OBS Studio plugins: 13 camera styles, one-scene "Chat" and "React" layouts, and a stinger maker with your logo. Windows 64-bit, OBS Studio 33+.*

---

## Qué incluye

**🎨 Estilos de vídeo**: 13 estilos para tu cámara, el juego o la escena entera, con un solo control de intensidad: Natural, Cine, Cálido, Frío, Neón, Duotono, VHS, CRT, Glitch, Aberración cromática, Píxel, Remolino y Ojo de pez.

**💬 Charlar y Reaccionar**: una sola escena para todo el directo. *Charlar* agranda tu cámara y pixela el fondo; *Reaccionar* pone delante la captura del juego o la pantalla, con marco y sombra. Se encienden y se apagan con el ojo del filtro, y todo vuelve a su sitio.

**✨ Tu stinger**: crea tu transición con logo sin editar vídeo. 10 animaciones (barridos, cortina, puertas, círculo, ola, fluido, pintura y glitch), tu logo en PNG, un texto opcional y los colores de tu canal.

Todo funciona en la tarjeta gráfica y gasta muy poco: menos de 0,1 ms por fotograma a 1080p en una RTX 5060. Aún no está probado en gráficas integradas.

## Instalar

1. Descarga `NeoFX-…-instalador.exe` desde [Releases](https://github.com/piradev-py/neofx/releases/latest).
2. Cierra OBS y ejecuta el instalador.
3. Abre OBS y sigue «Cómo empezar».

Requisitos: Windows de 64 bits y OBS Studio 33 o posterior.

## Cómo empezar

| Plugin | Dónde está |
|---|---|
| Estilos de vídeo | Clic derecho en tu cámara, juego o escena → Filtros → + → «NeoFX: estilo de vídeo» |
| Charlar y Reaccionar | Clic derecho en tu cámara → Filtros → + → «NeoFX: modo de escena» (la cámara, por encima de la captura en la lista de fuentes) |
| Duplicar una fuente con otros filtros | Fuentes → + → «NeoFX: copia de fuente» |
| Transición con tu logo | Transiciones de escena → + → «NeoFX: stinger» |

Para desinstalarlo: apaga los modos Charlar y Reaccionar, cierra OBS y quítalo desde Configuración de Windows → Aplicaciones → NeoFX.

## Compilar

Se compila en Windows con [w64devkit](https://github.com/skeeto/w64devkit) contra las cabeceras de OBS Studio 33.0.3:

1. Descomprime w64devkit en `.herramientas/compilador/w64devkit`.
2. Clona OBS en la misma versión: `git clone --depth 1 --branch 33.0.3 https://github.com/obsproject/obs-studio .herramientas/obs-studio`.
3. Crea `.herramientas/config/obsconfig.h` con:
   ```c
   #pragma once
   #define OBS_DATA_PATH "../../data"
   #define OBS_PLUGIN_PATH "../../obs-plugins/64bit"
   #define OBS_PLUGIN_DESTINATION "obs-plugins/64bit"
   #define OBS_INSTALL_PREFIX ""
   #define OBS_RELEASE_CANDIDATE 0
   #define OBS_BETA 0
   ```
4. Con OBS Studio instalado (enlaza contra sus DLL): `./compilar.ps1 -Plugin neofx-video` (o `neofx-escenas`, `neofx-stinger`). Con `-Instalar` lo copia a OBS (ciérralo antes).
5. El instalador se crea con [Inno Setup](https://jrsoftware.org/isinfo.php) en `.herramientas/innosetup`: `./empaquetar.ps1`.

Las pruebas (`pruebas/`, `probar.ps1`) cargan cada plugin en el motor de OBS sin abrir la interfaz.

## Avisos

NeoFX es un proyecto independiente de Pira Gaming. No forma parte de OBS Studio ni tiene relación con el OBS Project.

El código y el logo se han creado con ayuda de inteligencia artificial.

Software libre con licencia [GPL v2 o posterior](LICENSE), sin garantía de ningún tipo.
