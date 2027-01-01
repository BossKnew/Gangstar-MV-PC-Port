<div align="center">

<img src="../icon.png" alt="Gangstar: Miami Vindication" width="120" height="120">

# Gangstar: Miami Vindication para PC

**Vuelve a Miami en Windows con teclado y ratón.**

[![Versión para PC](https://img.shields.io/badge/release-v1.1.0-4de7ca?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/tag/v1.1.0)
[![Windows x64](https://img.shields.io/badge/platform-Windows%20x64-8cc8eb?style=for-the-badge&labelColor=313f53)](#requirements)
[![MIT](https://img.shields.io/badge/license-MIT-fa99eb?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/blob/main/LICENSE)

[English](../../README.md) | [Deutsch](README_de.md) | **[Español](README_es.md)** | [Français](README_fr.md) | [日本語](README_ja.md) | [한국어](README_ko.md) | [Português](README_pt.md) | [Русский](README_ru.md) | [简体中文](README_zh-Hans.md) | [繁體中文](README_zh-Hant.md)

<img src="../gmv-menu.png" alt="Menú principal" width="49%"> <img src="../gmv-drive.png" alt="El perfil de Miami reflejado en el agua junto a un coche con llamas pintadas" width="49%">

</div>

> [!NOTE]
> **Un agradecimiento especial** a [@Adriansyah101](https://github.com/Adriansyah101). Su proyecto [GangstarMiamiVindication-PC-Port](https://github.com/Adriansyah101/GangstarMiamiVindication-PC-Port) nos sirvió de referencia para esta adaptación.

## ✨ Características principales

- Juega **hasta en 4K a 30 o 60 FPS**, con pantalla completa sin bordes y sincronización vertical. El límite baja a 30 FPS en segundo plano y a 10 FPS al minimizar la ventana.
- Elige **FSR 3 o XeSS** por separado para el reescalado y la generación de fotogramas. Según la GPU, puedes reducir la latencia con AMD Anti-Lag 2 o Intel XeLL y usar multiplicadores de hasta 2× con FSR 3 o 6× con XeSS.
- Los textos y el HUD conservan la resolución de salida. Elige **SMAA 1x Ultra** o **MSAA 4×** con Alpha to Coverage para suavizar hojas y vallas. El filtrado anisotrópico llega a **16×**.
- Los **reflejos mejorados** recuperan los mapas de entorno originales de los coches y añaden reflejos en espacio de pantalla a la carrocería y las ondulaciones del mar.
- La **iluminación diurna y nocturna** recupera el sol, la luna y sus halos. Al anochecer se iluminan las farolas y las ventanas. Activa sombras dinámicas para personas y vehículos, niebla por distancia y altura, SSAO y resplandor (Bloom).
- Ajusta la **distancia de dibujado y la densidad de NPC** por separado hasta **4×**. Una mayor distancia extiende el mar. Al aumentar la densidad hay más tráfico, peatones y coches aparcados. Los vehículos y peatones aparecen y desaparecen de forma gradual.
- La **IA del tráfico** mejora los giros, la distancia de seguridad y la prioridad en los cruces. Los coches pueden maniobrar marcha atrás para salir de un atasco y frenar con más suavidad a baja velocidad.
- Muévete en diagonal y corre sin guardar el arma. La cámara usa la entrada directa del ratón y vuelve detrás del coche tras tres segundos sin moverlo. El minimapa señala armerías, agencias de alquiler y talleres cercanos.
- Pulsa **F6** para ver la profundidad y los datos de la cámara o **F7** para ver los vectores de movimiento.

<a name="requirements"></a>

## 💻 Requisitos del sistema

- Windows 10 u 11 (x64), Direct3D 12 con Shader Model 6.0 y MSAA 4×, y Media Foundation con decodificación H.264.
- Tu propia copia legal de **Gangstar: Miami Vindication 1.0.0 para Mac (i386)**. El repositorio no incluye los archivos del juego.

## 📦 Instalación

La **versión 1.1.0** corrige un fallo que podía cerrar el juego tras la introducción si había un mando XInput conectado.

Descarga [GangstarMV-PC-1.1.0-Windows-x64.zip](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/download/v1.1.0/GangstarMV-PC-1.1.0-Windows-x64.zip) o [compila el código fuente](#build).

1. Extrae el ZIP en una carpeta con permisos de escritura.
2. Coloca la carpeta `GangstarMV.app` completa junto a `GangstarMV.exe`.
3. Ejecuta `GangstarMV.exe`. La primera vez se generará `GMV.AOT64.exe` en tu equipo. Deja `GangstarMV.app` en su sitio.

Si actualizas desde una versión anterior, extrae el ZIP en una carpeta nueva y copia allí `UserData\saves`. Deja que el lanzador vuelva a generar `GMV.AOT64.exe`.

<details>
<summary>Verificar los archivos del juego</summary>

Ejecuta `.\GangstarMV.exe --inspect .\GangstarMV.app` en la carpeta extraída para comprobar los archivos sin iniciar el juego.

Para seleccionar otra copia, ejecuta `GangstarMV.exe --choose`.

**SHA-256** · `Contents/MacOS/GangstarMV`

`3f8a8b3f7ff91f65e9f207fe5892e1bc37a1fa79d4b34abc9ee1d9b954c41933`

</details>

## 🌐 Idiomas

El juego utiliza los archivos de idioma originales. Si Windows está en chino, el programa solicita primero el chino y usa el inglés como alternativa. El nuevo menú **Graphics** está en inglés.

## 💾 Partidas guardadas y configuración

Antes de actualizar, haz una copia de `UserData\saves`. El progreso se guarda en los puntos de control.

| Archivo | Contenido |
| --- | --- |
| `Gangstar2.sav` | Progreso de la partida |
| `Gangstar2.preferences` | Preferencias del juego |
| `display.bin` | Resolución y pantalla completa |
| `graphics.bin` | Límite de FPS, sincronización vertical y gráficos |

## 🎮 Controles

| Acción | Control |
| --- | --- |
| Moverse o conducir | WASD |
| Correr | Shift |
| Entrar o salir de un vehículo | F |
| Mirar alrededor / apuntar / disparar | Mover el ratón / botón derecho / botón izquierdo |
| Liberar el cursor temporalmente | Alt |
| Abrir el mapa o volver | Esc |
| Confirmar o avanzar en el diálogo | Enter / Space |
| Profundidad y cámara / vectores de movimiento | F6 / F7 |

## 🖥️ Pantalla y gráficos

Si no hay una resolución guardada, el juego inicia a **2560 × 1440** en pantallas de al menos 1440 píxeles de alto y a **1280 × 720** en las demás. Puedes elegir entre 1280 × 720, 1920 × 1080, 2560 × 1440 y 3840 × 2160.

| Menú | Ajustes (valores predeterminados en negrita) |
| --- | --- |
| Video | **Modo ventana** · 30 / **60 FPS** · **VSync activada** |
| Graphics 1/4 | Reescalado y generación de fotogramas **desactivados** · **Calidad** / Equilibrado / Rendimiento |
| Graphics 2/4 | **4× MSAA** · **AF 16×** · Reflejos y sombras **activados** |
| Graphics 3/4 | Densidad y distancia **2×** · Niebla e iluminación diurna y nocturna **activadas** |
| Graphics 4/4 | SSAO y Bloom **activados** |

Pulsa **OK** para aplicar los cambios de **Options → Video**. Los de **Options → Graphics** se guardan automáticamente. El reescalado se encarga del suavizado de bordes. La generación de fotogramas permite superar el límite de FPS de renderizado.

<a name="build"></a>

## 🛠️ Compilar desde el código fuente

Coloca la carpeta completa `GangstarMV.app` en la raíz del repositorio.

Instala las herramientas de C++20 para x64 de Visual Studio con MASM, el SDK de Windows con DXC, CMake 3.25 o posterior, Ninja y Rust (`x86_64-pc-windows-msvc`). Abre PowerShell en la raíz del repositorio.

```powershell
.\Build.ps1
.\out\Release\GangstarMV.exe
```

<details>
<summary>Opciones de compilación y SDK opcionales</summary>

- Si la carpeta está en otra ubicación, usa `.\Build.ps1 -Bundle 'D:\Games\GangstarMV.app'`. Añade `-Test` para ejecutar las pruebas.
- Para activar FSR 3 o XeSS, coloca el SDK correspondiente en `sdk\FidelityFX-SDK-2.4.0` o `sdk\XeSS-SDK-3.0.2` antes de compilar. Usa `-SdkRoot` para indicar otra carpeta principal.
- La primera vez, Cargo descarga las versiones fijadas de las dependencias. Conserva `GMV.AOT64.exe` y `translated.obj` solo en tu equipo, ya que contienen código traducido del juego.
- [Crear el ZIP para Windows](../../packaging/README.md) · `.\Build.ps1 -Portable -Test`

</details>

## 🧩 Compatibilidad

La compilación traduce el ejecutable de Mac a x64 en tu equipo. La versión de Windows utiliza Direct3D 12 y XAudio2. Gameloft Live y More Games están desactivados. Aún no se ha probado toda la campaña.

## ⚖️ Licencia

La licencia [MIT](../../LICENSE) solo cubre el código original de esta adaptación. No otorga derechos sobre el juego, el código traducido, las ilustraciones, el icono, las capturas ni las fuentes. Los [componentes de terceros](../../THIRD_PARTY_NOTICES.md) conservan sus propias licencias.

Este proyecto no oficial es independiente de Gameloft.
