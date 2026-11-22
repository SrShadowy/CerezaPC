# SHADOW_CHANGES.md — Registro de Modificações Estruturais (CerezaPC)

Este documento registra as implementações estruturais, otimizações e correções efetuadas no projeto **CerezaPC** (Linux First / Vulkan 1.3 / SDL3).

---

## 1. Lifter AArch64 SIMD & Resolução de Crashes de Execução
- **Causa Raiz do Crash**: O jogo crashava ao sair da primeira tela de loading (`0x710017b774`) devido a instruções SIMD não implementadas invocando `guest_unimpl`.
- **Instruções Traduzidas em `tools/lifter/recomp.py` e `src/runtime/rt_ext.h`**:
  - `simd-misc`: `SQXTUN` / `SQXTUN2` (saturating extract narrow assinado/não assinado), `SHLL` / `SHLL2` (shift left long).
  - `simd-i3`: `SABD` / `UABD` (absolute difference), `SHADD` / `UHADD` (halving add), `SRHADD` / `URHADD` (rounding halving add), `SQDMULH` / `SQRDMULH` (saturating doubling multiply high).
  - `simd-shift`: `SQSHRUN` / `SQSHRUN2` / `SQRSHRUN` / `SQRSHRUN2` (signed shift right unsigned saturate), `UQSHRN` / `UQSHRN2` / `UQRSHRN` / `UQRSHRN2` (unsigned shift right saturate), `SRSRA` / `URSRA` (rounding shift right and accumulate).
- **Resultado**: 100% das instruções SIMD traduzidas (cobertura total de 99,91% de todo o binário `main.elf`). Execução contínua sem crashes após o load inicial.

---

## 2. Engenharia Reversa do Decodificador Oodle Kraken (`main.elf`)
- Desmontagem e verificação exata dos ponteiros da API de streaming do Oodle Kraken embutidos no binário de Bayonetta Origins:
  - `OO_SIZE_NEEDED`: `GUEST_BASE + 0x14d730` (`OodleLZDecoder_MemorySizeNeeded`)
  - `OO_CREATE`: `GUEST_BASE + 0x14d870` (`OodleLZDecoder_Create`)
  - `OO_DESTROY`: `GUEST_BASE + 0x14da20` (`OodleLZDecoder_Destroy`)
  - `OO_DECODE_SOME`: `GUEST_BASE + 0x14da40` (`OodleLZDecoder_DecodeSome`)
- Atualizado `src/runtime/pkz_dump.c` para descompactar os 39 pacotes DAT de shaders (89 MB) em 0.1s diretamente em `cache/vk_containers2`.

---

## 3. Pré-compilação de Shaders & Eliminação de Stutter / 15 FPS
- **Resolução de Arquivo**: Configurado `src/runtime/nvn_vk_m4.c` e `boot.c` para detectar `shader_000.pkz` e o diretório de containers local `cache/vk_containers2`.
- **Startup Hold**: O primeiro boot retém no primeiro frame para compilar 8.071 módulos de shaders em paralelo utilizando todos os núcleos da CPU.
- **Cache de Pipelines**: Shaders compilados são gravados no cache Vulkan (`cache/vk/`), permitindo boots subsequentes instantâneos a 60 FPS fixos.

---

## 4. Tela de Loading / Splash com Thumbnail do Jogo (`pcmenu.c`)
- Implementada rotina `load_bmp_background` em `src/runtime/pcmenu.c` para carregar a arte oficial em alta resolução (`src/resources/thumbnail.bmp`, 1200x675) e dimensionar de forma bilinear/proporcional para qualquer resolução nativa da janela.
- Substituída a engrenagem e textos legados de Bayonetta 3 ("WITCH TIME") por:
  - Banner superior estilizado: "BAYONETTA ORIGINS: CEREZA AND THE LOST DEMON".
  - Overlay de vinheta translúcida escura no terço inferior para máximo contraste e legibilidade.
  - Indicador numérico de progresso em tempo real (`%`, contagem de stages concluídos de ~8.000, tempo estimado restante ETA).
  - Barra de progresso contínua com gradiente lilás/violeta.
  - Desativação do relógio mecânico de B3 quando a thumbnail do jogo está ativa.

---

## 5. Modularização do Launcher Qt6 (`launcher/`)
- Desacoplamento da arquitetura do launcher em módulos coesos e classes especializadas:
  - `launcher/core/config.py`: Gerenciamento unificado de configurações (`ConfigManager`, `GraphicsConfig`, `ControlsConfig`).
  - `launcher/core/logger.py`: Sessão persistente de log com anotação em tempo real e buffer circular.
  - `launcher/core/runner.py`: Subprocesso do executável nativo SDL3/Vulkan com telemetria e pipes de log.
  - `launcher/ui/theme.py`: Paleta de cores, tipografia e estilização QSS Linux First.
  - `launcher/ui/components.py`: Widgets reutilizáveis (cards, sliders, botões de ação).
  - `launcher/ui/tabs.py`: Abas organizadas de Dashboard, Gráficos, Controles e Logs.
  - `launcher/ui/window.py`: Janela principal Qt6 com hot-reload de status e inicialização do jogo.

---

## 6. Mini-SDK C++20 (`SDK/` e `src/sdk/`)
- Módulos POD limpos com alinhamento SIMD garantido (`Vec2`, `Vec3`, `Vec4`, `Quat`, `Mat4`).
- Suíte de validação empírica em `tools/qa/sdk_test.sh` aprovada com 100% de sucesso.
- Auditoria de engenharia `./tools/qa/audit.sh` validada com 0 erros e 0 avisos em todos os 6 estágios.

---

## 7. Recompressão ASTC Correto e Vinheta sem Blocos

### 7.1 Causa raiz
O sintoma de "grade/blocos" sobre a vinheta escura da tela de título vinha de duas falhas independentes, ambas fora do decodificador ASTC (que já reportava `0 invalid blocks`):

1. **`astc_recompression = bc1 | bc7` nunca funcionava** (`src/runtime/nvn_vk_tex.c`, `src/runtime/nvn_vk_fmt.c`).
   `nvn_front_tex_read()` escolhe o *payload* a partir de `vt->bc7` e `vt->bw`:
   `vt->bc7 ? 3 : (decode && bw == 4 ? 2 : decode)`. O `vt->bc7` só era ligado pelo pacote offline
   (`nvn_front_tex_bc7`), nunca pelo modo `bc7` do `graphics.ini`. O resultado era o pior possível:
   - `bc7` criava uma imagem `VK_FORMAT_BC7_*` (16 B/bloco) e enviava **RGBA8** (4 B/txel) para dentro dela —
     bytes de tamanho errado virando blocos: grade visível sobre toda a textura;
   - `bc1` criava uma imagem BC1 (8 B/bloco) mas o caminho de leitura não existe (não há encoder BC1) e caía no
     mesmo descompasso de payload.
   Só o modo `bc3` estava correto. O padrão (`uncompressed` → RGBA8) sempre esteve correto, o que explica por que
   trocar a configuração não mudava nada.

2. **`heal_video_plane()` reescrevia texturas R8 do jogo inteiro** (`src/runtime/nvn_vk_copy.c`).
   A função, criada para remendar o plano Y de vídeo, testava apenas
   `format == 0x1 && size == w*h && w >= 640 && h >= 360`. Esse teste **não distingue** o plano Y de um filme de
   qualquer outra textura R8 do jogo (máscaras, LUTs, mapas de efeito, as próprias camadas da tela de título).
   Toda textura R8 ≥ 640×360 tinha os valores de luminância `< 20` substituídos por interpolação dos vizinhos e do
   frame anterior, o que aparece exatamente como uma grade de blocos sobre gradientes escuros.

### 7.2 Correções
- `src/runtime/nvn_vk_tex.c`: `vt->bc7` passa a ser derivado do próprio formato da imagem
  (`VK_FORMAT_BC7_*`), de modo que imagem e payload sempre concordam; `bpb/bw/bh` consideram BC3 **e** BC7.
- `src/runtime/nvn_vk_fmt.c`: modo `bc1` removido do mapeamento (não existe encoder BC1 no projeto); permanecem
  `uncompressed` (padrão), `bc3` e `bc7`.
- `src/runtime/gfx_options.c/.h`: `astc_recompression` aceita `uncompressed | bc3 | bc7`; `bc1` é resolvido para
  `bc3` com aviso (`WARNING`) e o modo efetivo é registrado em log (`INFO`) na inicialização.
- `src/runtime/nvn_vk_copy.c`: `heal_video_plane()` agora é **opt-in** (`WT_VK_HEAL_VIDEO=1`) e nunca roda por
  padrão; o teste de formato continua documentado como incapaz de separar vídeo de outras texturas R8.
  `realloc` sem checagem de falha corrigido nos dois pontos da função.
- `config/graphics.ini` e `config/graphics.ini.example`: chave documentada com os modos reais e o custo de cada um.

### 7.3 Validação empírica
- **BC7 vs BC3 (gradiente escuro com ruído, o caso da vinheta):** BC7 **50,7 dB** contra BC3 **40,0 dB** — BC7 é a
  escolha correta quando se quer economizar VRAM sem blocos visíveis.
- **Execução real (RX 9070 XT / RADV):** `uncompressed` usa **1216 MB** de imagens; `bc7` usa **512 MB**
  (−704 MB), com **0 falhas de chamada Vulkan** e **0 mensagens de validação** nos dois casos.
- **`WT_SDK_SELFTEST=1`:** novo teste `astc_payload_selftest` roda os encoders reais e valida 16 B por bloco 4×4 e
  o round-trip de cada modo (BC3 44,5 dB / BC7 99,0 dB). O teste foi verificado nos dois sentidos: passa com o
  payload correto e **falha** (10,6 dB) quando os bytes de BC3 são lidos como BC7.
- `tests/runtime_selftests.c` era **código morto** (não era compilado por nenhum alvo); passou a ser compilado em
  `tools/build/build_game.py`, então a suíte roda de fato com `WT_SDK_SELFTEST=1`.
