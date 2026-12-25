[English](README.md) | **Español** | [Português (Brasil)](README.pt-BR.md)

# Monochrome PS3 — v3.0.0

Cliente nativo de streaming musical **Lossless FLAC** para **PlayStation 3** desarrollado en C99 sobre **PSL1GHT v2**, con renderizado 2D 100% acelerado por hardware **RSX GPU** a **60 FPS** y transporte **TLS 1.2 (BearSSL)**.

<p align="center">
  <a href="https://paypal.me/nopeman321"><img src="https://img.shields.io/badge/Donate-PayPal-00457C?logo=paypal&logoColor=white" alt="Donate via PayPal"></a>
</p>

## Características Principales (v3.0.0)

- **Audio Lossless FLAC en Tiempo Real (`dr_flac` + `libaudio`):**
  - Anillo de streaming progresivo de **24 MB en XDR** + anillo SPSC lock-free de **12 s PCM** (`48 kHz` estéreo `float32`).
  - **Passthrough Bit-Exact** para pistas nativas de `48 kHz` y resampler polifásico **Lanczos-Sinc (16 taps × 128 fases)** para `44.1 / 88.2 / 96 / 176.4 / 192 kHz`.
  - **Seek Dual:** instantáneo en RAM (`<10 ms`) dentro de la ventana de 24 MB y seek por **HTTP `Range`** (`<1 s`) con validación **CRC-8** de frames FLAC para pistas Hi-Res `>24 MB`.
  - **Caché Offline en HDD (`/dev_hdd0/tmp/monochrome/cache`):** cuota automática LRU de hasta 25 pistas / 512 MB, reproducible **100% sin conexión a internet** desde la pestaña *Caché Offline* de la Biblioteca.
- **Renderizador 2D Hardware RSX (`librsx` + `cgcomp`):**
  - Shaders NV40 compilados (`ui_2d.vpo` / `ui_2d.fpo`) con batching dinámico de hasta `65,536` vértices por frame y recorte hardware `rsxSetScissor`.
  - Texturas de fondo, carátulas LRU (16 slots PNG/JPEG) y atlas tipográfico proporcional `512×256` EPX-AA alojados directamente en **RSX Local VRAM** con filtrado bilineal hardware.
  - 4 modos de visualizador a 60 FPS: *Espectro 32 Barras*, *Malla Topográfica 3D*, *Anillo Radial de Frecuencia* y *Osciloscopio Vib-Ribbon*.
- **Pila de Red Resiliente (`net_hal` + BearSSL 0.6):**
  - Endpoint `https://apiv2.monochrome.st/default` con soporte de redirecciones `301/302/303/307/308`, `Transfer-Encoding: chunked`, **TLS 1.2 Session Resumption**, reutilización **HTTP/1.1 `Keep-Alive`** y sincronización automática de reloj vía cabecera HTTP `Date:`.
- **Interfaz 10-Foot TV en Español, Inglés y Portugués:**
  - Left Rail en modo overlay sin reflow, cuadrículas 2D de tarjetas editoriales, cola de reproducción editable de 64 pistas, biblioteca persistente en JSON (`library.json`) y configuración unificada atómica (`config.cfg`).

## Controles DualShock 3

| Botón / Stick | Acción Global / Contexto |
|---|---|
| **D-Pad / Stick Izquierdo** | Navegar listas, cuadrículas 2D (4 columnas) y teclado virtual (con repetición DAS/ARR) |
| **Stick Derecho (Arriba / Abajo)** | Ajuste de volumen maestro en vivo con Toast HUD (`0%–100%`) |
| **X (Cruz)** | Reproducir / Pausa / Abrir álbum, artista o playlist / Escribir tecla |
| **O (Círculo)** | Volver a pantalla de origen / Abrir menú lateral (Left Rail) / Cerrar modal |
| **Cuadrado** | Abrir/Cerrar Visualizador a pantalla completa / Borrar en teclado / Quitar pista en Cola |
| **Triángulo** | Abrir/Cerrar Cola de reproducción / Insertar espacio en teclado |
| **L1 / R1** | Cambiar pestaña superior (o pista anterior/siguiente dentro del Visualizador) |
| **L2 / R2** | Retroceder / Avanzar posición en la pista (`L2` en Cola cambia modo *Repetir: OFF/TODOS/UNO*) |
| **SELECT** | Marcar/Desmarcar pista como Favorita (`[ * FAV ]`) / Reabrir teclado en Búsqueda / Vaciar Cola |
| **START** | Ejecutar búsqueda (en teclado) / Alternar Play-Pausa |

## Activación de Sesión (QR + App Companion Android)

- **Emparejamiento por QR en red local (`session_pairing`):** Tras la pantalla inicial, Monochrome PS3 muestra un código QR y levanta un servidor HTTP local en la PS3 para recibir de forma directa el token de sesión (`playback-session`) sin escribir en consola.
- **App Companion para Android (`android-companion/`):** Aplicación nativa en Kotlin (`minSdk 24` / Android 7.0+) con escáner QR integrado (`ZXing`) y `WebView` de `https://monochrome.st` que detecta automáticamente el token al iniciar reproducción y lo envía a la PS3 por LAN.

## Compilación (Docker `ps3dev` / PSL1GHT v2)

```bash
docker run --rm -v "$PWD":/src -w /src usm-ps3dev:cg make clean pkg
```

El paquete instalable para PS3 (HEN / CFW / RPCS3) se genera en `monochrome_ps3.pkg` (Title ID: `MONO00024`, Categoría XMB: `AM`).

## Apoyar el proyecto

Si este proyecto te resulta útil, puedes apoyar su desarrollo aquí: https://paypal.me/nopeman321
