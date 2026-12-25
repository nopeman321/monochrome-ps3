[English](README.md) | [Español](README.es.md) | **Português (Brasil)**

# Monochrome PS3 — v3.0.0

Cliente nativo de streaming de música **Lossless FLAC** para **PlayStation 3**, desenvolvido em C99 sobre **PSL1GHT v2**, com renderização 2D 100% acelerada por hardware na **RSX GPU** a **60 FPS** e transporte **TLS 1.2 (BearSSL)**.

<p align="center">
  <a href="https://paypal.me/nopeman321"><img src="https://img.shields.io/badge/Donate-PayPal-00457C?logo=paypal&logoColor=white" alt="Donate via PayPal"></a>
</p>

## Principais Recursos (v3.0.0)

- **Áudio Lossless FLAC em Tempo Real (`dr_flac` + `libaudio`):**
  - Buffer circular de streaming progressivo de **24 MB em XDR** + buffer circular SPSC lock-free de **12 s PCM** (`48 kHz` estéreo `float32`).
  - **Passthrough Bit-Exact** para faixas nativas de `48 kHz` e resampler polifásico **Lanczos-Sinc (16 taps × 128 fases)** para `44.1 / 88.2 / 96 / 176.4 / 192 kHz`.
  - **Seek Duplo:** instantâneo na RAM (`<10 ms`) dentro da janela de 24 MB e seek via **HTTP `Range`** (`<1 s`) com validação **CRC-8** de frames FLAC para faixas Hi-Res `>24 MB`.
  - **Cache Offline no HDD (`/dev_hdd0/tmp/monochrome/cache`):** cota automática LRU de até 25 faixas / 512 MB, reproduzíveis **100% sem conexão com a internet** a partir da aba *Cache Offline* da Biblioteca.
- **Renderizador 2D em Hardware RSX (`librsx` + `cgcomp`):**
  - Shaders NV40 compilados (`ui_2d.vpo` / `ui_2d.fpo`) com batching dinâmico de até `65,536` vértices por frame e recorte por hardware `rsxSetScissor`.
  - Texturas de fundo, capas LRU (16 slots PNG/JPEG) e atlas tipográfico proporcional `512×256` EPX-AA armazenados diretamente na **RSX Local VRAM** com filtragem bilinear por hardware.
  - 4 modos de visualizador a 60 FPS: *Espectro 32 Barras*, *Malha Topográfica 3D*, *Anel Radial de Frequência* e *Osciloscópio Vib-Ribbon*.
- **Pilha de Rede Resiliente (`net_hal` + BearSSL 0.6):**
  - Endpoint `https://apiv2.monochrome.st/default` com suporte a redirecionamentos `301/302/303/307/308`, `Transfer-Encoding: chunked`, **TLS 1.2 Session Resumption**, reutilização de **HTTP/1.1 `Keep-Alive`** e sincronização automática de relógio via cabeçalho HTTP `Date:`.
- **Interface 10-Foot TV em Espanhol, Inglês e Português:**
  - Left Rail em modo overlay sem reflow, grades 2D de cards editoriais, fila de reprodução editável de 64 faixas, biblioteca persistente em JSON (`library.json`) e configuração unificada atômica (`config.cfg`).

## Controles do DualShock 3

| Botão / Stick | Ação Global / Contexto |
|---|---|
| **D-Pad / Stick Esquerdo** | Navegar listas, grades 2D (4 colunas) e teclado virtual (com repetição DAS/ARR) |
| **Stick Direito (Cima / Baixo)** | Ajuste de volume master ao vivo com Toast HUD (`0%–100%`) |
| **X (Cruz)** | Reproduzir / Pausar / Abrir álbum, artista ou playlist / Digitar tecla |
| **O (Círculo)** | Voltar à tela de origem / Abrir menu lateral (Left Rail) / Fechar modal |
| **Quadrado** | Abrir/Fechar Visualizador em tela cheia / Apagar no teclado / Remover faixa da Fila |
| **Triângulo** | Abrir/Fechar Fila de reprodução / Inserir espaço no teclado |
| **L1 / R1** | Trocar aba superior (ou faixa anterior/seguinte dentro do Visualizador) |
| **L2 / R2** | Retroceder / Avançar posição na faixa (`L2` na Fila altera o modo *Repetir: OFF/TODOS/UM*) |
| **SELECT** | Marcar/Desmarcar faixa como Favorita (`[ * FAV ]`) / Reabrir teclado na Busca / Esvaziar Fila |
| **START** | Executar busca (no teclado) / Alternar Play-Pausa |

## Ativação de Sessão (QR + App Companion Android)

- **Emparelhamento por QR na Rede Local (`session_pairing`):** Após a tela inicial, o Monochrome PS3 exibe um código QR e inicia um servidor HTTP local na PS3 para receber diretamente o token de sessão (`playback-session`) sem precisar digitar no console.
- **App Companion para Android (`android-companion/`):** Aplicativo nativo em Kotlin (`minSdk 24` / Android 7.0+) com scanner QR integrado (`ZXing`) e `WebView` de `https://monochrome.st` que detecta automaticamente o token ao iniciar a reprodução e o envia à PS3 pela LAN.

## Compilação (Docker `ps3dev` / PSL1GHT v2)

```bash
docker run --rm -v "$PWD":/src -w /src usm-ps3dev:cg make clean pkg
```

O pacote instalável para PS3 (HEN / CFW / RPCS3) é gerado em `monochrome_ps3.pkg` (Title ID: `MONO00024`, Categoria XMB: `AM`).

## Apoie o Projeto

Se este projeto for útil para você, você pode apoiar o desenvolvimento dele aqui: https://paypal.me/nopeman321
