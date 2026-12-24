<p align="center">
  <a href="https://neofxobs.com"><img src="docs/banner.png" alt="NeoFX: efectos pro para tu directo en OBS" width="100%"></a>
</p>

<h3 align="center">Plugins gratis para OBS, fáciles de usar.</h3>

<p align="center">
  <a href="https://neofxobs.com"><img src="https://img.shields.io/badge/%F0%9F%8C%90%20VER%20LA%20WEB-neofxobs.com-8b3dff?style=for-the-badge&labelColor=1a0f33" alt="Abrir neofxobs.com" height="46"></a>
</p>

<p align="center">Vídeos, descargas, cómo instalarlo y dudas: todo está en <a href="https://neofxobs.com"><b>neofxobs.com</b></a>.</p>

| | Para qué | Descarga |
|---|---|---|
| 🎨 **NeoFX Visual** | 13 estilos de cámara, modos Charlar, Reaccionar y Mover, y transiciones con tu logo | [Última versión](https://github.com/piradev-py/neofx/releases/latest) |
| 🔗 **NeoFX Link** | Juega en un PC y emite en otro, sin capturadora | [Versiones de Link](https://github.com/piradev-py/neofx/releases?q=NeoFX+Link) |
| 🖼️ **NeoFX Overlay** | Marco de cámara, banner, fondos animados y carteles de inicio, pausa y fin | [Versiones de Overlay](https://github.com/piradev-py/neofx/releases?q=NeoFX+Overlay) |

Windows de 64 bits y OBS Studio 33 o posterior. Si al instalar sale un aviso azul de Windows, pulsa **«Más información» → «Ejecutar de todas formas»**. Las novedades de cada versión están en [Releases](https://github.com/piradev-py/neofx/releases) y los fallos o ideas, en [Issues](https://github.com/piradev-py/neofx/issues).

<p align="center"><sub><i>English: free, lightweight, beginner-friendly OBS Studio plugins. NeoFX Visual (camera styles, one-scene layouts, stinger maker), NeoFX Link (send video and audio from your gaming PC to your streaming PC, no capture card) and NeoFX Overlay (camera frame, banner, animated backgrounds and starting/break/ending screens).</i></sub></p>

<br>

<details>
<summary><h2>🛠️ Para desarrolladores: cómo compilarlo</h2></summary>

Se compila en Windows con [w64devkit](https://github.com/skeeto/w64devkit) contra las cabeceras de OBS Studio 33.0.3:

1. Descomprime w64devkit en `.herramientas/compilador/w64devkit`.
2. Clona OBS en la misma versión: `git clone --depth 1 --branch 33.0.3 https://github.com/obsproject/obs-studio .herramientas/obs-studio`.
   Para NeoFX Link, además: `git clone https://github.com/openmediatransport/libvmx .herramientas/libvmx` (commit `31724bb`, licencia MIT).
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
4. Con OBS Studio instalado (enlaza contra sus DLL): `./compilar.ps1 -Plugin neofx-video` (o `neofx-escenas`, `neofx-stinger`, `neofx-overlay`). Con `-Instalar` lo copia a OBS (ciérralo antes).
5. El instalador se crea con [Inno Setup](https://jrsoftware.org/isinfo.php) en `.herramientas/innosetup`: `./empaquetar.ps1` (con `-Link` u `-Overlay` para su instalador propio).

Las pruebas (`pruebas/`, `probar.ps1`) cargan cada plugin en el motor de OBS sin abrir la interfaz. Las imágenes de este README se generan desde `docs/fuente/`.

</details>

---

<p align="center">
  <img src="logo/iconos/neofx-64.png" width="40" alt=""><br>
  Hecho con 💜 por <b>Pira Gaming</b> para quien empieza en el streaming.<br>
  <sub>NeoFX es un proyecto independiente: no forma parte de OBS Studio ni tiene relación con el OBS Project.<br>
  El código y el logo se han creado con ayuda de inteligencia artificial. Software libre con licencia <a href="LICENSE">GPL v2 o posterior</a>, sin garantía de ningún tipo.</sub>
</p>
