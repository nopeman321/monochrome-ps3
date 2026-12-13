# Changelog — Monochrome PS3

## [v3.0.0] — 2026-12-13

### Renderizador 2D 100% Hardware RSX GPU (Fase 4)
- **Pipeline NV40 con Shaders `.vpo`/`.fpo` (`shaders/ui_2d.vcg`, `shaders/ui_2d.fcg`):** Sustitución total del rasterizador por software en CPU por un motor 2D acelerado por hardware RSX con batching dinámico de vértices (`65,536` vértices/frame en doble buffer) y `rsxSetScissor` hardware, alcanzando **60.0 FPS estables con <5% de uso del Cell PPU**.
- **Texturas y Atlas Tipográfico en VRAM Local (`GCM_LOCATION_RSX`):** Atlas proporcional `512×256` supersampleado 2× con anti-aliasing EPX-AA y filtrado bilineal hardware (`GCM_TEXTURE_LINEAR`), permitiendo escalado continuo en los 7 tamaños de fuente (`75%–160%`) y soporte completo Latin-1 (`ES/EN/PT`).
- **Optimización de Memoria XDR:** Reducción de `HOST_SIZE` de `20 MB` a `8 MB`, liberando **12 MB de memoria XDR** al eliminar los shadow framebuffers intermedios.

### Motor de Audio Lossless FLAC y Red TLS 1.2 (Fases 1 y 3)
- **Migración a `https://apiv2.monochrome.st/default` + Redirecciones HTTP `301/302/303/307/308`:** Soporte de URLs firmadas CDN de hasta 2 KB y decodificación incremental `Transfer-Encoding: chunked`.
- **Resampler Polifásico Lanczos-Sinc (`16 taps × 128 fases`):** Conversión de alta precisión para flujos FLAC desde `8 kHz` hasta `192 kHz` (incluyendo `44.1`, `88.2` y `176.4 kHz`) hacia la salida nativa `48 kHz LPCM` de PS3, manteniendo passthrough bit-exact en pistas de `48 kHz`.
- **Seek Dual (RAM `<10 ms` + HTTP `Range` `<1 s`):** Salto instantáneo en memoria dentro del anillo de `24 MB` y reconexión automática por `Range: bytes=<offset>-` para pistas Hi-Res `>24 MB` o saltos hacia adelante no descargados, con sincronización al siguiente frame FLAC validado por **CRC-8 (`poly 0x07`)**.
- **BearSSL Session Resumption + HTTP `Date` Clock Sync + `Keep-Alive`:** Caché de sesiones TLS 1.2 (8 hosts), sincronización automática de fecha UTC frente a consolas PS3 con pila CMOS agotada, y sockets TLS persistentes HTTP/1.1 `Keep-Alive` en catálogo y carátulas.
- **Hardening de `cJSON` a 64 bits:** Soporte nativo `int64_t`/`uint64_t` (`valueint64`/`valueuint64`) para IDs Snowflake de 18–19 dígitos sin pérdida de precisión IEEE-754.

### Experiencia de Usuario 10-Foot TV y Biblioteca Persistente (Fases 2 y 3)
- **Left Rail en Modo Overlay sin Reflow + Iconos Vectoriales:** El área principal permanece fija en `x0 = 82 px` mientras el menú lateral se despliega con scrim translúcido e iconos geométricos vectoriales.
- **Cuadrículas 2D de Tarjetas Editoriales y Teclado Colapsable:** Tarjetas cuadradas 1:1 para Álbumes y Artistas, teclado virtual con símbolos (`- ' & . / :`) que se pliega automáticamente al buscar, y drill-down real de Playlists (`%s/playlists/%s`).
- **Biblioteca Personal Persistente (`library.json`) y Modo Offline HDD:** Pestañas de Favoritos, Recientes, Caché Offline HDD (`/dev_hdd0/tmp/monochrome/cache/*.flac` reproducible 100% sin internet) y Álbumes.
- **Controles DualShock 3 Avanzados:** Soporte multi-mando (7 puertos), Stick Izquierdo con DAS/ARR, Stick Derecho vertical para volumen en vivo con Toast HUD, cola editable (`CUADRADO` quitar, `SELECT` vaciar, `L2` modo Repeat) y Ajustes organizados en 3 sub-pestañas.

### Activación de Sesión por QR, App Companion Android y Estabilidad (2026-12-13)
- **Emparejamiento QR + Servidor LAN (`session_pairing.c`):** Codificador QR Version 3-L (29×29) en pantalla y servidor HTTP local no bloqueante en PS3 para recibir, validar contra `apiv2.monochrome.st` y persistir el token de sesión en `config.cfg`.
- **App Companion Android (`android-companion/`):** Aplicación Kotlin (`minSdk 24` / Android 7.0+, `targetSdk 34`) con escáner QR, guardado de IP de PS3 y `WebView` integrado de `https://monochrome.st` con envío automático del token por LAN.
- **Corrección de Crash al Adelantar Pistas Hi-Res (`audio_engine.c`, `dr_flac.h`, `Makefile`):** Reposicionamiento directo y seguro del bitstream FLAC en saltos RAM/HTTP `Range`, protección frente a underflow en búsqueda binaria de `dr_flac` y compilación con `-DNDEBUG` para evitar `abort()` hacia el XMB.
- **Corrección de Salida al XMB desde Overlay:** Alineación de ciclo `platform_prepare_frame()` / `platform_flip()` mientras el menú XMB in-game está abierto.
