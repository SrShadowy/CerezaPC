# Roadmap Técnico — CerezaPC

Planejamento arquitetural e técnico para a implementação do port nativo de **Bayonetta Origins: Cereza and the Lost Demon** (Nintendo Switch, 2023) para PC (Linux & Windows), baseado em **recompilação estática (AOT)** e renderização direta **Vulkan 1.3 + SDL3**.

> **Status de plataforma (2026-11-30)**: o binário nativo entregue hoje é **apenas ELF/Linux**. O suporte nativo a Windows está planejado na **Fase 8** (LLVM-MinGW / Clang + mingw-w64 UCRT). Até lá, as menções a Windows/PE neste documento e no `README.md` indicam o **alvo**, não um build disponível.

---

## 1. Visão Geral e Alvos Arquiteturais

| Componente | Nintendo Switch Original | CerezaPC (Port Nativo) |
|---|---|---|
| **CPU / Arquitetura** | ARM Cortex-A57 (ARMv8-A AArch64) @ 1.02 GHz | Tradução estática AOT (AArch64 → C) executada nativamente em x86_64 / ARM64 host |
| **API Gráfica** | NVN (Nvidia Maxwell Tegra X1) | **Vulkan 1.3** direto (com transcodificação ASTC → BC7/DXT para GPUs de 2 GB de VRAM como GTX 1050) |
| **Sistema Operacional** | Horizon OS Microkernel (Nintendo Switch) | Camada HLE nativa em C / C++20 sobre **POSIX / Linux First** e Windows (Fase 8, planejado) |
| **Entrada (Input)** | Joy-Cons (Controle bimanual independente) | **SDL3 Gamepad API** nativo + Mapeamento ergonômico Teclado & Mouse |
| **Áudio** | Wwise sobre `nn::audio` | Decodificação nativa / PCM direcionado via **SDL3 Audio Stream** |
| **Vídeo / Cutscenes** | Stagefright / VP9 (`movie::`) | Descompactação e reprodução nativa via **FFmpeg** embutido |

---

## 2. Fases de Execução Técnica

### Fase 0: Infraestrutura Base, Governança e Sala Limpa
- [x] Criação do repositório limpo (`CerezaPC`).
- [x] Definição de governança e isolamento estrito em `CLEANROOM.md` (Política BYOG).
- [x] Configuração de regras invioláveis de engenharia em `AGENTS.md`.
- [x] Blindagem do controle de versão com `.gitignore` e `.gitattributes`.
- [x] Script de auditoria automatizada de sala limpa e limites modulares (`tools/qa/audit.sh`).

---

### Fase 1: Análise Estática do Dump e Mapeamento de Interfaces
- [x] **Extração e Descompressão de NSOs**:
  - Conversor limpo implementado em `tools/extract/nso2elf.py` (suporte a LZ4 e validação SHA-256).
  - Conversão validada: `main.elf` (30.8 MB), `sdk.elf` (13.5 MB) e `rtld.elf` (17.8 KB).
- [x] **Identificação da Versão do Nintendo SDK**:
  - Binários `sdk` (Build ID `357efc19...`) e `rtld` (Build ID `567cdd4c...`) idênticos aos de Bayonetta 3 (`nnSdk 13.3.2`, `NVN 13.3.2`).
- [x] **Mapeamento de Middleware e Formato RomFS**:
  - RomFS leve (2.7 GB), pacotes PlatinumGames `.pkz` (Kraken), áudio Wwise.
- [x] **Tabela de Símbolos e Exceções C++**:
  - 314 símbolos dinâmicos mapeados em `SDK/symbols.toml`.

---

### Fase 2: Pipeline de Tradução Estática (AArch64 → C)
- [x] **Motor de Elevação (Lifter)**: Recompilador de páginas e geração de chamadas de funções diretas.
- [x] **Geração Modular de Unidades**: Particionamento e compilação paralela com cache (`Fast-Relink`).

---

### Fase 3: Runtime Horizon OS HLE (Linux First / POSIX / SDL3)
- [x] **Kernel e Threads Hóspedes**: Mapeamento preemptivo para threads POSIX.
- [x] **Sistema de Logging Unificado do Runtime**: `src/runtime/cereza_log.h` e `.c` com níveis (DEBUG, INFO, WARN, ERROR, FATAL) e persistência em `logs/game.log`.
- [x] **Serviços de Sistema Fundamentais**: `nn::os`, `nn::fs`, `nn::time`, `nn::hid`.
- [x] **Arquitetura e Separação de Runtime & Hooks**:
  - Contratos comuns limpos `runtime_abi.h` e `guest_mem.h` (≤ 120 linhas).
  - Isolamento de estado e fatiamento modular dos hooks em `src/hooks/` (`hooks_timing`, `hooks_gfx`, `hooks_resolve`, `hooks_ui_aspect`, todos ≤ 350 linhas; `hooks_input`, `hooks_debug`, `hooks_geo` e `hooks_ui_options` removidos por falta de uso).
  - Casca fina no shim (`game_shim.c` ≤ 300 linhas).
  - Extração de diagnósticos e profiling de `boot.c` para `boot_diag.c` / `boot_diag.h` (boot ≤ 300 linhas).
- [x] **Isolamento de Plataforma e Modularização do Runtime (Linux First / Regra 5)**:
  - Camada de abstração de plataforma POSIX nativa: `src/platform/os_file.h` e `src/platform/os_sync.h` (≤ 150 linhas).
  - Isolamento de testes de diagnóstico (`*_selftest`) fora do runtime, centralizados em `tests/runtime_selftests.c` e `tests/runtime_selftests.h`.
  - Refatoração modular de `nnfs.c` (1663 linhas decomposto em `nnfs_internal.h` ≤ 120, `nnfs.c` ≤ 300, `nnfs_pkz.c`, `nnfs_romfs.c`, `nnfs_save.c`, `nnfs_account.c`), eliminando 100% de `<windows.h>` e chamadas Win32 no HLE de sistema de arquivos.
  - Limpeza e remoção de `<windows.h>` em `nnsdk.c` (262 linhas), `nnsdk2.c` (177 linhas) e `nvn_sdk.c` (159 linhas).
  - Descompactação de código comprimido e documentação de constantes nomeadas em `nvn_vk_dlss.c` e `nvn_vk_fg.c`.
  - Modularização do motor de texturas `tex_decode.c` (1517 linhas decomposto em `tex_internal.h` ≤ 120, `tex_swizzle.c`, `tex_png.c`, `tex_bc.c`, `tex_bc_enc.c`, `tex_astc.c`, `tex_astc_parts.c`, `tex_decode.c`, todos estritamente ≤ 450 linhas).

---

### Fase 4: Camada Gráfica NVN sobre Vulkan 1.3 & Perfil Low-VRAM
- [x] **Reconstrução do Motor Gráfico Vulkan 1.3 Puro (Linux First / Zero OpenGL)**:
  - Eliminação total e definitiva do legado OpenGL (`nvn_gl.c`) e remoção da dependência `-lGL`.
  - Reescrita do motor gráfico a partir do zero em unidades modulares limpas (`src/runtime/nvn_vk/`): `nvn_vk_ctx.h`, `nvn_vk_device.c`, `nvn_vk_swapchain.c`, `nvn_vk_tex.c`, `nvn_vk_cmd.c`, `nvn_vk_pipeline.c`, `nvn_vk_bridge.c`.
  - Renderização dinâmica nativa com **`VK_KHR_dynamic_rendering`** (dispensando `VkRenderPass` e `VkFramebuffer` obsoletos).
  - Sincronização moderna com **`VK_KHR_synchronization2`** e controle de estado estendido (**Extended Dynamic State**).
  - Apresentação de swapchain SDL3 de alta fidelidade com escalonamento bilinear em hardware (`vkCmdBlitImage`), garantindo imagens nítidas da resolução interna nativa (720p) para qualquer monitor (1080p, 1440p, 4K).
- [x] **Tradução Limpa de Vídeo e Texturas**:
  - Eliminação de hacks destrutivos em texturas R8 (removido `heal_video_plane`), preservando máscaras, vinhetas e gradientes da tela de título.
  - Decodificação fiel de texturas ASTC para RGBA8 e deswizzling de blocos lineares Tegra direto para staging buffers.
- [x] **Perfil Low-VRAM**: Mapeamento para transcodificação ASTC -> BC7 para placas de 2 GB (GTX 1050).
- [x] **Correção de Áudio e Volume Hóspede**: Detecção de `cereza-game` no runtime `nnaudio.c` e volume padrão 100%.
- [x] **Correção de Artefatos de Vinheta (Macroblocks)**: Correção de bordas e alpha uniforme no decodificador BC3, com fallback ASTC RGBA8 puro (`WT_VK_ASTC_BC=0`).
- [x] **Correção de Geometria 3D no Driver NVIDIA**: Seleção de profundidade de alta precisão 32-bit (`VK_FORMAT_D32_SFLOAT`).
- [x] **Orientação de Render Targets Off-screen e Winding Vulkan**: Tratamento de viewport positivo para alvos fora de tela e inversão do front-face sob viewport negativo (`WT_VK_OFFSCREEN_VP`, `WT_VK_FLIPFACE`).
- [x] **Motor `cvk` próprio, independente do Eden** (`src/runtime/cvk/`, `renderer = cereza`): M0 estrutura ✅, M1 device/swapchain/clear/apresentação ✅, M2 texturas/views/samplers/upload/write-watch ✅, M3 shaders/cache/workers/tela de preparação ✅, M4 draws gráficos (título e menus = Eden) ✅, M5 compute e coerência (gameplay = Eden até o portão) ✅, M6 cópias/consultas/0 MISSING ✅, M7 `resolution_scale` + upscaler bilinear plugável + vsync ✅ (FSR pela mesma interface depois), M8 Eden removido ✅; filtros de escala (nearest, bilinear, bicubic, zero_tangent, bspline, mitchell, gaussian, lanczos, area), FSR 1 e anti-aliasing FXAA/SMAA ✅; FSR 3.1 temporal (`upscaler = fsr3*`, experimental) e geração de quadros FSR ✅.
- [x] **Pipelines sem compilação durante o jogo** (`src/runtime/cvk/`):
  - **Pipeline library** (`VK_EXT_graphics_pipeline_library`, `cvk_gpl.c`, `cvk_pipebuild.c`): as partes caras (pré-rasterização e fragment shader) são compiladas quando o shader fica pronto e a tela de preparação espera por elas; no draw só um *fast link* (< 1 ms) e, em segundo plano, o link otimizado substitui o pipeline. `CVK_GPL=0` desliga.
  - **Descriptor sets por estágio** (vertex 0/1, fragment 2/3, decorações do SPIR-V do fragment remapeadas na criação do módulo), pré-requisito da library.
  - **Depth clamp dinâmico** (`VK_EXT_extended_dynamic_state3`): uma biblioteca de pré-rasterização por shader em vez de duas.
  - **Workers de pipeline** (`cvk_pipeq.c`) com fila urgente e de segundo plano; o assíncrono é só a alternativa para o que a library não cobre (o draw é pulado por alguns quadros). `CVK_PIPE_ASYNC=0` volta ao síncrono. Pipelines de compute compilados quando o shader fica pronto.
  - Medido na rota `fase1`: draws pulados de 10.070 para 0 (segundo início) / 508 (primeiro início, cache frio); a entrada de área passou de até 849 ms em pipelines para 3–16 ms.
- [x] **Ritmo no Wayland**: FIFO bloqueava o `vkAcquireNextImageKHR` ~38 ms por quadro (KWin a 144 Hz: 20 fps no modo 30 e no 60). No Wayland o vsync `on`/`display` usa MAILBOX (o compositor não rasga a imagem) com o relógio do runtime: 30,0 / 59,5 fps medidos; a geração de quadros continua em FIFO.

---

### Fase 5: Mini-SDK Limpo (`cereza_sdk`) & Validação Empírica (C++20)
- [x] **Arquitetura Modular (.hpp + .cpp)**:
  - Divisão estrita de headers de interface (`.hpp`) e arquivos de implementação (`.cpp`) em `SDK/core/`, `SDK/gameplay/`, `SDK/graphics/`, `SDK/storage/`.
  - Construção de biblioteca estática `build/libcereza_sdk.a` via `tools/build/build_sdk.sh` e CMake.
- [x] **Sistema de Logs Estruturado**: Módulo nativo `cereza::log` com níveis e callbacks.
- [x] **Engenharia Reversa Empírica (Anti-Regressão)**:
  - Bateria completa de testes em `tools/qa/sdk_test.cpp` e script automatizado `tools/qa/sdk_test.sh`.
  - 100% de cobertura de ABI (`static_assert`), vetores, memória virtual guest (`GMemPtr`), delta-time, Cereza, Cheshire, câmera isométrica e deadzones bimanual.
- [x] **Rotas de QA determinísticas** (`tools/qa/route.sh record|play <nome>`, `nnhid_replay.c`): durante a gravação e a repetição o passo de tempo do jogo é estável por quadro (mini-SDK `next_steady_frame_step`), então a mesma entrada cai no mesmo quadro; as rotas chegam ao gameplay e servem para medir travadas (`WT_HITCH`, MangoHud) e comparar capturas (`CEREZA_SHOT_EVERY`).

---

### Fase 6: Launcher Gráfico e Experiência do Desenvolvedor/Jogador
- [x] **Launcher PyQt6 com Tema Escuro**: Abas Jogar, Gráficos, Controles, Ferramentas & QA e Logs do Sistema.
- [x] **Imagens dos botões por dispositivo** (`src/runtime/prompts_cz.c`): PlayStation, Xbox ou as teclas do teclado, ao vivo;
  opção "Imagens dos botões" no menu F1 (Input) e na aba Controles, que também edita as teclas e o mouse do `[keyboard]`.
- [x] **Logging Centralizado no Launcher**:
  - Módulo `launcher/core/logger.py` com níveis `DEBUG`, `INFO`, `WARNING`, `ERROR`, `CRITICAL`.
  - Gravação persistente em `logs/launcher.log`.
  - Exibição com colorização em tempo real na aba "Logs do Sistema" e barra de status.
- [x] **Aba Desenvolvimento** (`launcher/ui/tabs/dev.py`): lista as rotas gravadas, grava uma nova com nome e repete uma existente (com variáveis opcionais), sobre `tools/qa/route.sh`.
- [x] **Capa como fundo da aba Jogar** e arte própria na tela de preparação de shaders (créditos das fan arts no `README.md`).

---

### Fase 7: SDK de Estado de Jogo e Memória (F0–F5 + validação real entregues)

Análise completa e registro de implementação em [`docs/sdk_game_state_analysis.md`](docs/sdk_game_state_analysis.md).

- [x] **F0 — build incremental**: `tools/build/build_sdk.sh` usa `-MMD` por objeto; `offsets.hpp` ficou só com as
  constantes de layout, `offsets_time.hpp` isola o `FrameClock` e os offsets de LOD foram para `model_lod.cpp`.
  Medido: alterar um offset de domínio recompila **1** unidade; alterar `runtime.hpp`, **2**.
- [x] **F1 — memória**: `SDK/core/memory.hpp` ganhou leituras `u8/u16/i32/f64`, `read_guest_ptr`,
  `read_guest_bytes`, `read_guest_cstring` e escritas `u32/u64`; `memory_scan.cpp` extraiu o AOB genérico de
  `model_lod.cpp` sem mudar sua API pública.
- [x] **Módulo de runtime do SDK**: `SDK/core/runtime.hpp` + `src/sdk/runtime.cpp` — `GameAddress`/`GameAnchor`/
  `GameSignature`, resolução atômica de endereços e **`runtime_capture`** para registrar endereços descobertos
  com o jogo aberto. Exportado para C em `SDK/cereza_sdk_c.h` + `src/sdk/c_api.cpp` (12 entry points novos).
- [x] **F2 parcial**: `save_library.cpp` — `storage_count_slots`, `storage_read_slot_summary` (nome da área em
  `0x8DC`) e `storage_read_library`. Horas/capítulo ficam em `0` até descoberta empírica (`// shortcut:`).
- [x] **QA**: seis novas suítes (`sdk_test_runtime`, `sdk_test_world`, `sdk_test_game_state`,
  `sdk_test_infos`, `sdk_test_saves` e os já existentes) com `static_assert` de POD/ABI, memória
  guest sintética e saves temporários; selftests Python (`anchors_sync`, `state_probe`,
  `infos_data`) na etapa 7/8 do `audit.sh`. `sdk_test.sh` 100% e `audit.sh` 0 erros.
- [x] **F3 — âncoras + mapa ao vivo**: `extract_symbols.py` (com `state_anchors.py`) gera 20 âncoras em
  `SDK/symbols.toml` em passe único, com xrefs de `CORE_CHAPTER_*`/`CORE_MAP_NAME_*` e 7 globais candidatos;
  `anchors_sync.py` valida a paridade com `game_anchors.hpp` no `audit.sh`. `SDK/gameplay/world.hpp` +
  `world_state.cpp` expõem `WorldSnapshot` (capítulo, ID/nome do mapa e chaves de localização) lido de
  endereços capturados; ponte C com `static_assert` de ABI; `sdk_test_world.cpp` cobre o caminho sintético.
- [x] **F4 — descoberta empírica (tooling)**: `tools/qa/state_probe.py` tira snapshots numéricos
  `CZSP1` via `/proc/<pid>/mem` (ou `cereza_sdk_probe_dump`), faz `diff` com heap limitado e ranqueia
  por `damage`/`item`/`time`/`area`, cruza os 7 candidatos e emite linhas `runtime_capture`;
  `--selftest` roda no `audit.sh`. `SDK/core/probe.hpp` + `state_probe.cpp` dão o caminho alternativo
  dentro do processo (buffer estático, zero alocação). `GameAddress` ganhou 6 slots nomeados (19 no
  total) e `SDK/gameplay/state.hpp` + `game_state.cpp` leem vida, magia, stamina, condições, itens e
  horas (`HH:MM:SS`), com ponte C e `static_assert` de ABI. Integração SDK→Python verificada com
  memória sintética.
- [x] **Execução empírica com o jogo aberto (2026-11-29)**: `tools/qa/state_confirm.py` (novo) lança o
  jogo como processo filho, espera entrar em gameplay e tira dois snapshots reais por `/proc/<pid>/mem`.
  Duas execuções independentes (frame-marks 1200→2880 e 1260→1980) **refutaram os 7 candidatos
  estáticos**: são ponteiros/tabelas, inalterados durante o jogo. O heurístico de `damage` foi
  corrigido (ponteiros lidos como `f32` denormal poluíam o ranking) e `--selftest` cobre o caso.
  Endereços que mudaram de fato foram catalogados em `docs/re_notes.md` §9, sem semântica confirmada.
- [x] **Detector de dano (`tools/qa/state_damage.py`, 2026-11-30)**: amostra a memória guest em
  rajada durante o jogo real e procura campos com **forma de HP** (platô → queda → platô),
  interpretando cada palavra como `u32` e `f32`; descarta timers, posições, ponteiros, flags e
  contadores de quadro. Tem `--selftest` no `audit.sh`, modo automatizado (`--route`) e modo
  **`--interactive`** (abre o jogo com janela, sem replay, para o jogador levar dano).
  Execução real com a rota `fps` (14 + 8 amostras) encontrou 10 candidatos que, após análise,
  eram **contadores regressivos 1–11 em pares idênticos** — não vida. O filtro foi endurecido
  (`--min-value 20`, `--min-drop 2`) e a re-análise/nova execução deram **0 candidatos**,
  confirmando que essa rota não provoca dano e que o detector não inventa falsos positivos.
- [x] **Rota de dano gravada e analisada (2026-11-30)**: `build/routes/Demage/input.rec`
  (790 eventos, ~3500 polls) rodada **3×** com `state_damage.py` (100 amostras a 0,5 s).
  Campos com queda sustentada e **reproduzíveis em duas execuções independentes**:
  `main+0x50c1eb4` (`2702→2584`, 5 quedas, **0 subidas**, 1ª mudança @44/@45),
  `main+0x50c1f2c` (`463→438`, @44), `main+0x50bd4d4` (`1166→784`, queda de −286),
  `main+0x50c20e8` / `main+0x50c0858` (`3500→3473` / `3449`). A amostra 46 reúne 23 campos
  e a 58 reúne 68 — assinatura dos eventos de combate. `state_damage.py` ganhou histórico
  (`history/run_*.json`), `--wait-frames`, séries completas em `all_series.json`, `report.txt`
  e emissão de `CEREZA_STATE_ADDRS`.
- [x] **Captura sem recompilar / sem versionar offsets**: `CEREZA_STATE_ADDRS="slot=0x..."`
  é lido uma vez por `runtime_initialize()` (`src/sdk/runtime.cpp`), com aviso para nomes
  desconhecidos e `static_assert`/testes de sanidade. Os campos de vitalidade passaram a ser
  lidos como **u32** (confirmado empiricamente) com o sentinela `0xFFFFFFFF` tratado como
  "não inicializado". Validação real: `libgame.so` relinkado, jogo rodando com
  `CEREZA_STATE_ADDRS=cereza_health=0x71050c1eb4` → `logs/infos.txt` com
  `addr_cereza_health=71050c1eb4`, `runtime_ready_count=5` e `cereza_health` real.
- [x] **Semântica confirmada pelo jogador (2026-11-30)**: na gravação ele chega à batalha,
  **deixa um inimigo bater na Cereza**, em seguida paralisa outro com magia, **sem chamar o
  Cheshire e sem atacar ninguém** — apenas a Cereza toma dano. Logo as **pétalas brancas
  caíram** e **não existe vida de inimigo nos dados**: todos os campos que caem pertencem à
  Cereza. `main+0x50c1eb4` fica confirmado como `CEREZA_HEALTH`. Série temporal do golpe:
  quedas @45 (−12), @48 (−5), @50 (−17), @51 (−2), **@52 (−80)**, @90 (−2), zero subidas.
  A variável foi persistida em `config/launcher.ini` (`extra_env`, arquivo ignorado pelo git),
  então **todo lançamento** já mostra a vida real na aba Infos — nenhum offset versionado.
- [x] **Interpretação refinada dos demais campos** (só da Cereza, sem ataque a inimigo):
  `main+0x50bd4d4` (`1168→784`: −218 @49, −80 @50, −68 @51, sem subidas) é o candidato
  mais forte a **magia/mana gasta na paralisação**; `main+0x50c1f2c` (`463→438`, **+1 @54**)
  e `main+0x50c20e8` / `0x50c0858` (`3500`, com subidas) são **medidores que regeneram**
  (stamina/recurso), não vida. Permanecem como candidatos documentados, **não** mapeados a
  slots — confirmar com uma rodada olhando o HUD de magia antes de fixar.
- [ ] **Próximo passo opcional**: confirmar `cereza_magic` e `cheshire_stamina` com uma rodada
  curta observando os medidores; depois capturar via `CEREZA_STATE_ADDRS` (sem recompilar).
- [x] **F5 — página "Infos" à parte**: `launcher/ui/tabs/infos.py` (arquivo próprio) + lógica de dados
  em `launcher/core/infos_data.py` (stdlib, testável sem Qt), registrada como nova aba do livro ao lado de
  "Game Chronicle". Mostra **estado ao vivo** (vida, magia, stamina, condições, itens, horas `HH:MM:SS`,
  capítulo, ID/chave/nome do mapa), **saves** (slots + nomes de área lidos de `userdata/save`) e
  **runtime/descoberta** (endereços resolvidos, âncoras, xrefs, candidatos), com `—` para campos ainda não
  capturados — nunca inventa valores. Telemetria `key=value` produzida por `src/sdk/infos_export.cpp`
  (`cereza_sdk_infos_write` / `_tick`), chamada por `h_frame_clock` a cada `WT_INFOS_EVERY_MS` ms
  (originalmente a cada 600 quadros; opt-in via `CEREZA_INFOS_FILE`, definido pelo `runner.py`). Traduções em `en.json`/`pt_BR.json`;
  `infos_data.py --selftest` no `audit.sh` e `sdk_test_infos.cpp` na suíte empírica.
  Verificado: `MainWindow` offscreen com a aba Infos, render e integração SDK → arquivo → página.
- [x] **Validação da telemetria no jogo real (2026-11-29)**: `build_game.py` relinkou `libgame.so`
  (176 MB) com o SDK novo em modo incremental (1 unidade recompilada). Execução real com
  `CEREZA_INFOS_FILE=logs/infos.txt` e `WT_INFOS_EVERY_MS=2000` produziu o arquivo (48 chaves),
  lido por `infos_data.py` e renderizado pela aba Infos em Qt offscreen. **Correção descoberta
  pela validação**: o registry de endereços não era inicializado no jogo — `infos_tick()` passou a
  fazer o bootstrap único de `runtime_initialize()`. Resultado real: `runtime_ready_count=4`,
  `addr_time_manager=7101db5750` e `addr_model_lod_selector=710142c8d8` (assinatura AOB
  confirmada no binário real). `state_confirm.py` agora também valida a telemetria.

> Diagnóstico final: `gameplay/cereza.cpp`, `cheshire.cpp`, `camera.cpp`, `input.cpp`, `render.cpp` e
> `storage/saves.cpp` **ainda são maquetes sintéticas** (operam sobre structs locais); a leitura real da
> memória guest está em `time.cpp`, `model_lod.cpp`, `memory.cpp`, `memory_scan.cpp`, `runtime.cpp`,
> `world_state.cpp`, `game_state.cpp`, `save_library.cpp`, `state_probe.cpp` e `infos_export.cpp`.
> As âncoras saíram de `offsets.hpp` e vivem em `src/sdk/game_anchors.hpp`, espelhadas por
> `SDK/symbols.toml` com paridade validada no `audit.sh`.

#### Estado final da Fase 7 (2026-11-29)

| Frente | Estado | Evidência |
|---|---|---|
| F0 — build incremental | 🟢 | `-MMD`; tocar um offset recompila **1** unidade |
| F1 — memória + AOB | 🟢 | leituras tipadas, `memory_scan.cpp`, suítes verdes |
| F2 — saves (parcial) | 🟢 | slots + nome da área; horas/capítulo aguardam descoberta |
| Módulo de runtime do SDK | 🟢 | 19 `GameAddress`, `runtime_capture`, ponte C |
| F3 — âncoras + mapa | 🟢 | 20 âncoras geradas, 4 xrefs, `WorldSnapshot` |
| F4 — descoberta empírica | 🟢 | `state_probe.py` + `state_confirm.py`; 2 execuções reais **refutaram** os 7 candidatos estáticos |
| F5 — aba "Infos" | 🟢 | `logs/infos.txt` real (48 chaves) lido pela UI em Qt offscreen |
| Validação no jogo real | 🟢 | `libgame.so` relinkado; `runtime_ready_count=4`, AOB confirmado em `0x710142c8d8` |
| Detector de dano | 🟢 | `state_damage.py`: 3 execuções reais (100 amostras cada), histórico e `--selftest` no `audit.sh` |
| Rota `Demage` + campos reproduzíveis | 🟢 | `0x50c1eb4` `2702→2584` com 0 subidas nas 2 execuções; `CEREZA_STATE_ADDRS` validado no jogo |
| Captura configurável (sala limpa) | 🟢 | nenhum offset de dump versionado; vida real em `logs/infos.txt` |
| **Semântica da vida** | 🟢 | confirmada: só a Cereza levou dano (sem ataques a inimigos); `0x50c1eb4` = `CEREZA_HEALTH` |
| Magia / stamina | 🟡 Candidatos | `0x50bd4d4` (magia), `0x50c1f2c`/`0x50c20e8`/`0x50c0858` (medidores que regeneram) — pendente confirmar no HUD |

Verificação final: `sdk_test.sh` 100% (11 suítes), `audit.sh` 0 erros / 12 avisos,
`build_game.py` incremental OK, `git diff --check` limpo. Nenhum dump, save ou telemetria
foi versionado (`logs/`, `build/`, `targets/`, `userdata/` fora do git).

---

### Fase 8: Port Nativo para Windows (LLVM-MinGW) — Em andamento

> **Decisão de toolchain (2026-11-30)**: **LLVM-MinGW (Clang + mingw-w64 UCRT)**, alvo PE x86_64.
> O MSVC `cl.exe` fica descartado: o runtime usa extensões GNU/Clang que ele não aceita
> (`__attribute__((constructor))` em `core/gamedll.c:42`, `optnone`/`noinline`, `-mcx16`, literais `ull`).
> O MinGW mantém o Clang (wrapper `<triple>-clang`, configurável em `build_target.py`) e permite compilar os branches `_WIN32` herdados do
> upstream (`src/runtime/UPSTREAM.md:179-206`) contra o `windows.h` real. Continua valendo o `AGENTS.md:37`:
> SDL3 + Vulkan + Clang/MinGW, com `<windows.h>` confinado aos backends de `src/platform/` (Regra 5.5).

**Estado atual (levantamento de 2026-11-30)**: o repositório produz **apenas ELF**.
`build/cereza-game`, `build/libgame.so`, `build/game.so` e `build/sdk_test` começam com `7F 45 4C 46`;
`build/wt_glslang.dll` também é ELF — é o `libwt_glslang.so` renomeado pelo alvo **Linux** do build
(alvo Windows agora gera um PE real).
Só o `launcher.bat` roda no Windows (abre a UI; o botão Jogar procura `build/cereza-game`).

- [ ] **8.1 — Dependências Windows**: fixar e documentar a obtenção local (sala limpa, nada
  versionado) das versões Windows de SDL3, Vulkan loader/headers, FFmpeg (`avformat`/`avcodec`/
  `swscale`/`swresample`/`avutil`), glslang e libopus. As flags de compilação/link Unix já foram
  trocadas em `build_target.py` (`-D_GNU_SOURCE`, `-fPIC`, `-ldl`, `-lpthread`,
  `-Wl,-rpath,$ORIGIN`, `-Wl,-z,stack-size` → `-lws2_32 -luser32 -lgdi32 -ladvapi32 -luuid
  -lole32 -lshell32 -ldbghelp -lpsapi` e `-Wl,--stack,67108864`); `CEREZA_VULKAN_LIB` ajusta o
  import lib do loader (padrão `vulkan-1`) e `CEREZA_CXX_LIB` o runtime C++ (padrão `-lc++`).
- [x] **8.2 — Alvo PE no build (2026-11-30)**: `--windows` implementado em
  `tools/build/build_game.py`, com a configuração isolada no módulo novo `tools/build/build_target.py`
  (`BuildTarget`: compilador, flags, includes, bibliotecas e nomes de artefato). Gera `game.dll` +
  `libgame.dll.a` (`--export-all-symbols`/`--out-implib`), `cereza-game.exe`, `wt_glslang.dll` PE de
  verdade (sem o `.so` renomeado), `libcereza_sdk_win.a` e pastas de objeto próprias (`obj_win/`,
  `obj_host_win/`, `obj_sdk_win/`) para nunca misturar ELF com COFF. `--show-config` inspeciona o alvo
  sem toolchain; logs com níveis via `logging`. **Anti-regressão**: `tools/qa/build_target_selftest.py`
  congela o alvo Linux como *golden master* (flags, includes, libs e nomes de artefato anterior à Fase 8)
  e valida os invariantes do PE no passo 7 do `audit.sh`; o comando `bash build_sdk.sh` do Linux
  continua com caminho absoluto, idêntico ao de antes. **Sem `bash` no PE**: `tools/build/build_sdk.py`
  é a fonte única de verdade do mini-SDK (incremental por `-MMD`), `build_sdk.sh` virou wrapper e
  `step_sdk()` chama o `.py` com `--cxx/--ar/--obj-dir/--lib/--no-pic`. `SDK/CMakeLists.txt` ganhou
  `if(WIN32)`/`if(MINGW)`/`if(MSVC)`, `target_link_libraries` e manteve as flags Linux intactas.
  **Ainda depende de 8.1/8.5**: nenhum link PE real foi feito (sem toolchain MinGW neste ambiente).
- [x] **8.3 — Include path** (2026-11-30): o alvo Windows não recebe mais
  `-I src/runtime/posix`; o `windows.h` real do mingw-w64 é usado. O shim `vk_glslang_shim.c` também
  deixou de neutralizar `__declspec(dllexport)` no PE, preservando os exports da DLL. O alvo Linux
  permanece bit a bit idêntico (stubs posix incluídos, `--embed-dir` na mesma posição).
- [x] **8.4 — Backends de plataforma (2026-11-30)**: os contratos `os_file.h` (144 linhas) e
  `os_sync.h` (107) ganharam um `#ifdef _WIN32` que inclui `os_file_win.h` / `os_sync_win.h`; os
  corpos POSIX **permanecem byte-idênticos** no `#else` (zero regressão no Linux). As **mesmas
  funções** com as **mesmas assinaturas** são declaradas nos headers Windows e implementadas em
  arquivos `.c` separados: `os_file_win.c` (236 linhas, `CreateFileW`/`ReadFile`/`WriteFile` com
  `OVERLAPPED` para `pread`/`pwrite`, UTF-8 → UTF-16, `MoveFileExW` para `rename`) e
  `os_sync_win.c` (112, `SRWLOCK`/`CONDITION_VARIABLE`, `QueryPerformanceCounter`, `Sleep`,
  `OpenProcess`). `<windows.h>` fica **só nos `.c`**, nunca nos HLE, e o tipo `os_mutex_t` do PE é
  opaco e alinhado (64 bytes) para não vazar tipos Win32. `step_runtime()` só adiciona os
  `_win.c` quando `TARGET.windows` — a lista de fontes do Linux não muda. `build_target_selftest.py`
  congela os corpos POSIX, a paridade de funções entre os dois contratos e a inclusão por `ifdef`.
  **Validação disponível**: headers Linux/PE e os dois `.c` compilam com `-fsyntax-only` (o `.c`
  contra um stub fiel das declarações Win32); compilação real com o SDK mingw-w64 segue pendente
  em 8.1 (não há toolchain MinGW neste ambiente).
- [x] **8.5a — `nnfs.c` fora da abstração (2026-12-01)**: migrado para `os_rmutex_t` (recursivo
  nos dois backends, `SRWLOCK`/`pthread_mutex_t` + dono atômico + profundidade, zero-init válido).
  **Bug de deadlock no PE encontrado e corrigido**: a primeira versão usava `CRITICAL_SECTION`, mas
  `nnfs.c:18` usa `OS_RMUTEX_INITIALIZER` (bytes zerados) sem `os_rmutex_init()`; `CRITICAL_SECTION`
  zerada é lida como travada (`LockCount=0`, inicializada seria `-1`) → o primeiro `fs_lock()` do
  jogo travaria. Reproduzido com `x86_64-w64-mingw32-gcc` + `wine`: versão antiga em **deadlock**;
  versão nova com 1,6 M travas aninhadas em 8 threads, contagem exata. Linux: mesmo teste sob
  ThreadSanitizer, zero corridas. O corpo POSIX de rmutex/rwlock foi para `os_lock_posix.h`
  (`os_sync.h` 165 → 110 linhas, teto 150) e `build_target_selftest.py` passou a somá-lo na
  paridade de funções com `os_sync_win.h`; a checagem "toolchain PE por caminho absoluto" agora é
  **SKIP** (não falha) em hosts sem toolchain PE. `nnhid.c` voltou a 300 linhas. Validação final:
  build Linux completo, rota `Demage` até 900 quadros com saída 0, `audit.sh` 0 erros.
  Obs.: este host tem `x86_64-w64-mingw32-gcc` (mingw-w64 GCC 16), mas `mingw_env.py` só procura
  cadeias clang (`msys2-clang64`/`llvm-mingw`), então o build `--windows` completo segue no Windows.
- [x] **Revisão do diff Windows (2026-12-01) — regressão Linux corrigida**: `nn/nnsdk2.c` passou a
  alocar com `plat_alloc` (no Linux um `mmap` cru, fora da tabela de regiões) e liberar com
  `VirtualFree(p, 0, MEM_RELEASE)`, que no stub Linux só libera regiões registradas → `EINVAL` e
  **vazamento** de todo bloco de `nn::os::FreeMemoryBlock`. Novo par `plat_free(p, size)` em
  `plat/plat.h` (`munmap` no Linux em `plat_posix_memory.h`, `VirtualFree(MEM_RELEASE)` no PE em `plat_win32.h`). As 14 unidades do runtime
  tocadas pelo port compilam limpas no Linux com `-Wall`.
- [x] **Achado: winpthreads encolhe a 8.5**: o build PE de 2026-11-30 (MSYS2 clang64) **já gerou
  `cereza-game.exe` e `game.dll`** (PE32+ x86-64) mesmo com ~200 chamadas `pthread_*`/`clock_gettime`
  ainda cruas em `cvk/`, porque o mingw-w64 traz **winpthreads**. A 8.5 não precisa trocar esses
  mutexes; o porte real é só o que winpthreads/CRT **não** cobrem (`mmap/mprotect`,
  `readlink("/proc/self/exe")`, `sysconf`, `posix_memalign`, `fsync`) e o que compila mas falha em
  runtime (como o rmutex acima). A afirmação "nenhum link PE real foi feito" (8.2/8.4) está superada.
- [x] **Primeiro build Windows que roda o jogo (2026-12-03)**: compilado no Linux (llvm-mingw + pacotes MSYS2 clang64,
  `tools/build/fetch_win_toolchain.py`, [`docs/windows-toolchain.md`](docs/windows-toolchain.md)) e empacotado em
  `dist/`. No wine chega à tela de título (captura conferida), com áudio e 30 fps; a preparação de shaders roda
  (18.505 estágios na 1ª vez). Faltava a surface Vulkan do Windows: o `cvk` pedia ao SDL uma janela que no Windows é
  Win32 (`cvk/cvk_wsi.h`, `cvk_wsi_sdl.c` / `cvk_wsi_win32.c`). **Não testado ainda num Windows real.**
- [ ] **8.5 — Runtime POSIX sem guard** (mapa arquivo-a-arquivo em
  [`docs/windows-port-8.5.md`](docs/windows-port-8.5.md)): isolar as ~40 unidades compiladas incondicionalmente pelo
  `step_runtime()` de `build_game.py` (`cvk/*` com pthread/`clock_gettime`/`sysconf`, `plat_posix_mem_linux.c` com
  userfaultfd + `/proc/self/pagemap`, `hostrt_crash_posix.c` com sinais + `/proc/self/task` (já guardado por `_WIN32`),
  `cvk_drawtrace.c` com `perf_event_open`, `boot.c:211` com `prctl`, `movie/*`, `hid/*`,
  `hooks_timing.c:35`). Completar o branch `_WIN32` de `plat/plat_win32.h` (faltam ~200 declarações
  que só existem no lado POSIX) e ligar o que já é nativo: `MEM_WRITE_WATCH`/`GetWriteWatch`
  (`nn/r2_imports.c:75`, `cvk/cvk_watch.c`), vblank `D3DKMT` (`display/display_vblank.c`),
  `waveOut` + `libopus-0.dll` (`audio/nnaudio_out.c`, `audio/nncodec_opus.c`), janela/raw input/DPI
  (`display/display_win32.c`) e unwind Win32
  (`core/hostrt_crash_win.c`).
- [x] **Saída PE em `build-win/` + DLLs ao lado do `.exe` (2026-12-01)**: o repo é compartilhado entre
  Linux e Windows e os dois alvos gravavam `build/wt_glslang.dll` (o build Linux trocou o DLL PE por um
  alias **ELF**, confirmado com `file`). O alvo `--windows` passou a gravar tudo em `build-win/` —
  **irmã** de `build/`, não filha, porque `graphics.ini`, `controllers.ini` e `mods.ini` são achados em
  `<pasta do exe>/../config` (`build-win/../config` = `<raiz>/config`). Novo `tools/build/pe_deps.py`
  (Python puro) lê a tabela de importação normal e delay-load do PE e resolve o **fecho transitivo**
  dentro de `<toolchain>/bin`: `step_runtime_dlls` copia para `build-win/` tudo que `cereza-game.exe`,
  `game.dll` e `wt_glslang.dll` puxam (SDL3, FFmpeg e suas dependências, glslang, libc++,
  winpthread), mais `libopus-0.dll` (carregada por `LoadLibrary`). `vulkan-1.dll` fica de fora de
  propósito (loader do driver em System32). Validado: parser idêntico ao `objdump` nos PEs reais
  (32 e 14 DLLs); simulação ponta a ponta; `pe_deps --selftest` e novas checagens no
  `build_target_selftest.py` dentro do `audit.sh`. `build-win/` no `.gitignore`.
  **Pendente no Windows**: recompilar (o `.exe` de 30/11 em `build/` é anterior à correção do
  deadlock) e validar o primeiro boot (8.8a).
- [x] **Pacote Windows em `dist/` (2026-12-01)**: `build_windows.bat` (raiz) → `tools/build/package_windows.py`
  compila `--windows` e gera `dist/CerezaPC-windows-<data>.zip` + `.sha256`. Layout: `bin/` (exe + DLLs),
  `config/` (`*.ini.example`; irmão de `bin/` para `<exe>/../config`), `Jogar.bat` (caminhos absolutos
  `%~dp0` para `main.elf`, `WT_ROMFS`, `WT_USERDATA`), `LEIA-ME.txt`, `targets/` e `userdata/` vazios
  (BYOG). Antes de zipar, cada binário precisa ser PE e toda DLL importada precisa estar no pacote ou
  ser do Windows; arquivos de dump/chave são recusados (sala limpa); o zip só aparece completo
  (escrita em `.tmp` + rename). Testado contra os PEs reais de 30/11: recusou com os 8 DLLs faltantes
  e o `wt_glslang.dll` ELF. `--selftest` no `audit.sh`.
- [ ] **8.6 — Launcher**: `launcher/core/runner.py:22` passa a procurar `cereza-game.exe`; `:118`
  deixa de forçar `WT_OPUS_DLL=libopus.so.0`; `core/script_runner.py:36` troca o `bash` por detecção
  de plataforma (`.ps1`/`.bat`); `ui/tabs/tools.py` e `ui/tabs/dev.py` deixam de disparar `.sh`;
  `core/launch_options.py` desabilita MangoHud, GameMode, Gamescope, Wayland/X11 e PRIME no Windows
  (`config/launcher.ini` já vem com `mangohud = true`).
- [ ] **8.7 — QA anti-regressão**: portar `sdk_test.sh` e `audit.sh` (exigidos em 100% pelo `AGENTS.md`
  §6) e as rotas `route.sh` (`systemd-run`, `nice`, `/proc`), `perf_monitor.sh`/`leak_check.sh`
  (`nvidia-smi`, `/proc`, `pgrep`, `kill -9`); `state_probe.py`/`state_damage.py`/`state_confirm.py`
  leem `/proc/<pid>/mem` e precisam de `ReadProcessMemory`. Hoje são 9 scripts bash sem equivalente
  `.bat`/`.ps1`.
- [x] **8.8 — Documentação alinhada (2026-11-30)**: `README.md` e `CLEANROOM.md` deixaram de afirmar
  que o Windows já roda — resíduo da época em que o upstream era Win32, antes do Linux First. Ambos
  apontam para a Fase 8; `README.md` ganhou nota de status, requisito de Windows marcado como
  planejado e o `launcher.bat` documentado como "só a interface". `docs/windows-port-8.5.md` registra
  o mapa do isolamento POSIX.
- [ ] **8.8a — Validação empírica no Windows**: primeiro boot → gameplay com
  `VK_LAYER_KHRONOS_validation` e bateria em GPU NVIDIA (GTX 1050 2 GB, orçamento de VRAM < 1 GB),
  itens ainda pendentes mesmo no Linux (§3, "Renderer"). WSL2/WSLg **não** conta como port nativo.

> **Critério de conclusão**: `cereza-game.exe`, `game.dll` e `wt_glslang.dll` são PE; o launcher inicia
> o jogo; `sdk_test` e `audit` passam 100% no Windows; nenhum artefato de dump versionado.

---

## 3. Pendências Conhecidas

### Plataforma Windows (Fase 8, planejada)
- [ ] **O suporte a Windows é alvo, não entrega**: nenhum PE é gerado ainda (`build/wt_glslang.dll`
  é o ELF renomeado do alvo Linux) e `README.md:9,33,122` / o cabeçalho e a §1 do `ROADMAP.md`
  falam em Windows como se estivesse pronto — resíduo da época em que o upstream rodava em Win32.
  Checklist completo na **Fase 8**.
- [ ] **Toolchain definida**: LLVM-MinGW (Clang + mingw-w64 UCRT); MSVC descartado pelas extensões
  GNU/Clang do runtime (`core/gamedll.c:42`). Nenhum build ou execução Windows foi testado até aqui.

### Desempenho
- [x] **Anti-teleporte nas primeiras cenas + telemetria fora do frame** (2026-11-29, `logs/game.log`):
  um hitch de 137..1292 ms fazia `apply_real_time_frame_step()` entregar `step=2.0` (2 ticks de
  16,67 ms num único quadro) e a personagem saltar; o caminho `real_step` foi limitado a 1 tick.
  **Revisto em 2026-12-26**: esse teto deixava o jogo em câmera lenta abaixo de 60 fps; voltou aos
  2 ticks do console (item seguinte).
  `infos_tick()` deixou de contar quadros (600 = 4,2 s a 144 fps) e passou a cadência por
  **tempo** (`WT_INFOS_EVERY_MS`, 10 s), com a escrita numa thread de telemetria e `tmp` + `rename`
  atômico — sem `fopen`/`fsync` na thread do jogo (Regra 5.4). `hooks_timing.c` e os asserts de
  `sdk_test_time.cpp` / `sdk_test_infos.cpp` acompanham. Diagnóstico completo nos logs da sessão.
  **QA do hook**: rotas `WT_PLAY` caem em `fixed_step` e não exercitam esse teto; a flag explícita
  `WT_QA_REAL_STEP=1` força `real_step` (replay **não** determinístico, nunca ligada pelo `route.sh`)
  e `timing_ab.sh <s> <rota> <quadro> 1` asserta `modo=real_step` + o marcador do teto. Medido na
  `FPS_Low`: `step` máximo 1.000, 9/7 quadros com o clamp, 0 traps. O A/B de replay passou a ser
  alinhado por quadro (`CEREZA_EXIT_FRAME`, tempo de parede até o mesmo N), não por janela de 10 s.
- [x] **Queda 144 → ~85 fps reproduzida e isolada** (2026-11-29, rota gravada `FPS_Low`):
  `route.sh play FPS_Low` entra na cena de **891 draws/quadro** e estabiliza em 79..87 fps com
  `max` de 14..22 ms (sem hitch). `timing_ab.sh 60 FPS_Low` deu **86.9 (telemetria off) vs
  87.1 (on)** — I/O não custa nada. No `cvk`: 0 variantes traduzidas, 0 pipelines falhos,
  `submits waiting for the GPU` de 0,07 ms/quadro, texture uploads 0,03 ms/quadro: **não é GPU,
  nem streaming, nem shader no draw** — é CPU do código liftado. A causa específica foi achada
  depois (item abaixo): a função mais quente estava compilada a **-O0**. O A/B `frame_rate=60`
  não foi feito (sem override por env; `graphics.ini` não foi alterado).
- [x] **`optnone` no hotspot: +50% de fps na `FPS_Low`** (2026-11-30): `perf cycles:u` (7938
  amostras) deu **81% em `libgame.so`** e **`f_71011e124c` sozinha com 37,10%** — 7.113 linhas
  em `build/gen/c_017d.c`, marcada `__attribute__((optnone, noinline))` pelo
  `OPTNONE_LIMIT=4000` do `build_game.py` (166 funções; há uma de 158k linhas, que justifica o
  limite global). Implementada **allowlist seletiva** (`tools/build/optnone_allow.txt` +
  `CEREZA_OPTNONE_ALLOW`), com o `.optnone.h` no critério de staleness: o build recompilou **1
  unidade** em 13,3 s e 0 na 2ª vez. A/B até o quadro 4000: **57,4/52,4 s → 36,8/36,5 s (−33%)**,
  última janela **84/88 → 128/132 fps**, hotspot caiu para **12,07%**, 37 símbolos globais
  idênticos, 0 traps. `f_71011e53fc` (novo topo, 13,69%) tem só 268 linhas e **nunca** foi
  `optnone` — é trabalho real. `route.sh play FPS_Low` no build final: 813 inputs, 0 traps.
  Pendente: amostrador `WT_PROF` continua morto no Linux (`g_main_ctx` é lido antes de ser
  atribuído em `boot.c:269`, e `SuspendThread`/`GetThreadContext` não existem no shim POSIX).
- [ ] **Envio de texturas na entrada de área**: depois dos pipelines, é o maior engasgo restante (70–136 envios, 83–229 ms, mais ~200 ms esperando a GPU no primeiro quadro da área).
- [ ] **Geração de quadros no Wayland**: ainda em FIFO, provavelmente com o mesmo bloqueio do acquire (~38 ms) que o vsync normal tinha.
- [ ] **Variantes de shader criadas no draw** (atributos inteiros, saídas forçadas): 15–60 por rota não passam pelo warm-up da pipeline library e caem na alternativa assíncrona.
- [ ] **Primeiro início**: a tela de preparação leva ~30 s com cache frio (~6.800 bibliotecas); do segundo início em diante, 0,5–2 s.

### Taxas acima de 90 fps (levantado em 2026-11-30)
- [x] **Velocidade do passo corrigida** (2026-12-26): o passo conta ticks de 60 Hz e o console entrega 2,0 por quadro a 30 fps (4,0 no modo de 15 fps). O teto do `real_step` passou de 1,0 para 2,0 (4,0 no modo de 15 fps); as rotas `WT_REC`/`WT_PLAY` andavam a menos da metade da velocidade (`30/fps`) e agora usam `60/fps`; `WT_INT_STEP` entrega ticks inteiros em toda cena. Medido a 120 fps: passo 0,5 × 120 = 60 ticks/s.
- [ ] **Regravar as rotas de `build/routes/`** (gravadas na velocidade errada) e refazer com elas os testes da Jeanne, dos degraus e dos QTEs.
- [ ] **A lógica do jogo quebra acima de 90 fps.** O relógio original só entrega passo de 1 a 2; acima de 60 fps o port entrega passos menores (0,667 a 90, 0,5 a 120, 0,417 a 144). A 30, 60 e 90 nada acontece; a 120 e 144 aparecem: a Jeanne pisca/dá trancos no prólogo e chega a **cair do muro**, a Cereza falha em degraus altos. Não é determinístico (a rota `Jeanne` gravada a passo fixo caiu ao gravar e não cai ao repetir), e nenhum consumidor do passo foi isolado (`docs/re_notes.md`).
- [x] **"Animação em ticks inteiros" ligada por padrão** (`WT_INT_STEP`, 2026-12-26): lógica a 60 Hz (tick de 1,0), botões só nos ticks (`nnhid_tick.c`). A imagem fica com conteúdo de 60. Corrige a Jeanne na rota gravada; isolar quem consome mal o passo < 1 continua aberto (é o que falta para lógica acima de 60).
- [ ] **Saída: lógica a 60 + framegen.** Hoje Frame rate 60 + framegen já dá 60 → 120 com a lógica nativa (`docs/framegen_120hz.md`); falta validar esses defeitos nessa configuração e chegar a 144 (jogo a 72 + framegen) com vblank real via `VK_EXT_present_timing`. Alternativa se os artefatos do framegen incomodarem: interpolação de estado (câmera e ossos entre ticks).

### Renderer
- [ ] **Upscalers**: FSR 3.1 experimental; DLSS e FSR 4 experimentais e não testados.
- [ ] **Pipeline library em outros drivers**: testada só no RADV (RX 9070 XT); falta NVIDIA (alvo GTX 1050) e um driver sem a extensão.
- [ ] **Validação Vulkan**: rodar com `VK_LAYER_KHRONOS_validation` (não instalada no ambiente de teste).

### Dívida com o AGENTS.md (limites de linhas)
- [x] **`tools/qa/audit.sh` ampliado** (etapa 4/8, 2026-11-29): varre `src/runtime/` com allowlist para código
  gerado/vendored (`third_party/`, `gen/`, `gen_static/`, `split/`, `posix/`, `macos/`), aplica o teto de 450 aos
  motores e mantém o teto de 300 dos orquestradores na etapa 2. A dívida abaixo emite **aviso**; qualquer arquivo
  **novo** acima do teto é **erro** (anti-regressão). `cvk/cvk_internal.h` entrou na lista de contratos (≤ 120).
- [x] Refatorações concluídas que a lista antiga ainda dava como pendentes: `mx_translate.c` (2105 → 184),
  `nnpad_sdl.c` (1442 → 388), `plat_posix.c` (1302 → 283), `pcmenu.c` (1233 → 292) e `tools/qa/sdk_test.cpp`
  (365 → 44, fatiado em `sdk_test_*.cpp`).
- [x] **`core/hostrt.c` fatiado** (911 → 18): `hostrt.c` virou orquestrador fino de `runtime_init()`, e o código foi
  separado, verbatim, em `hostrt_report.c`, `hostrt_dispatch.c`, `hostrt_import.c`, `hostrt_image.c`,
  `hostrt_crash.c` e `hostrt_audit.c`, com contrato único `hostrt_internal.h`. Detalhes em `docs/hostrt-modules.md`.
- [x] **`cxx/nncxxrt.c` fatiado** (947 → 41): orquestrador fino de `register_cxxrt_imports()`, com a implementação
  verbatim em `cxxrt_mem.c`, `cxxrt_rtti.c`, `cxxrt_ehobj.c`, `cxxrt_ehstate.c`, `cxxrt_ehimage.c`,
  `cxxrt_ehflow.c` e `cxxrt_abi.c`, contrato `cxxrt_internal.h` (110 linhas). O `cxxrt_selftest.h` continua incluído
  no orquestrador. Detalhes em `docs/cxxrt-modules.md`.
- [x] **`plat/plat.h` fatiado** (465 → 39, 2026-12-01): virou seletor de plataforma. Windows em `plat_win32.h`;
  POSIX, verbatim e por assunto, em `plat_posix_{types,memory,atomic,threads,time,files,process,crt}.h` (todos
  ≤ 120 linhas). Saída do pré-processador idêntica antes/depois (Linux x86-64, macOS, ARM64); includers intocados.
- [x] **`nn/os_threads.c` fatiado** (785 → 53, 2026-12-01): orquestrador de `register_thread_imports()`; o código foi
  movido para `os_threads_sync.c` (tabela de objetos + mutex/evento/condvar/semáforo/MultiWait, 310),
  `os_threads_thread.c` (threads, core masks, TLS, fibers, 273) e `os_threads_sched.c` (sleep, prioridades, modelo de
  núcleos, 166), contrato `os_threads_internal.h`. Mesmas 74 entradas de import; harness com os handlers reais dá saída
  idêntica ao código antigo.
- [x] **`nn/nnfontll.c` fatiado** (832 → 249, 2026-12-01): orquestrador das chamadas do guest; arquivo de fonte em
  `fontll_sfnt.c` (199), rasterização em `fontll_raster.c` (174), contornos GDI em `fontll_outline_gdi.c` (107),
  contrato `fontll_internal.h`. O modo `FONTLL_TEST` saiu de `src/runtime/` (regra 5.5) para `tests/fontll/fonttest.c`;
  compilado com mingw e rodado no wine, dá saída idêntica ao original (Liberation Sans e Noto CJK `.ttc`).
- [ ] **`nn::fontll` sem glifos no Linux** (baixa prioridade: Cereza não importa `ScalableFontEngine`, só o `sdk.elf`
  tem esses nomes; vale para outro jogo do mesmo runtime): `fontll_outline_gdi.c` usa GDI, e no Linux as chamadas são
  os stubs que falham de `posix/win32_absent.h` (métricas e avanços certos, mapas de glifo vazios). Saída: um
  `fontll_outline_stb.c` com o `stb_truetype.h` que já está em `third_party/`, no lugar do GDI fora do PE.
- [x] **`audio/nnaudio.c` fatiado** (775 → 46, 2026-12-01): orquestrador de `register_audio_imports()`; AudioOut em
  `nnaudio_out.c` (380), amostras/tom/WAV em `nnaudio_pcm.c` (90), dispositivo em `nnaudio_device.c` (103), Opus em
  `nncodec_opus.c` (179), contrato `nnaudio_internal.h`. Mesmos 16 imports; harness com os handlers reais (2 e 6
  canais, volume, tom, WAV, 30 pacotes Opus reais) dá saída e WAV idênticos ao código antigo.
- [x] **`nvn/mx_ops.h` separado** (854 → 22, 2026-12-01): o header virou só o contrato (enum e `extern`s); as tabelas
  saíram do header (antes `static const`, uma cópia por unidade que as usava) para `mx_ops.c`, definidas uma vez; os
  dados ficaram em `mx_ops_list.inc` e `mx_ops_match.inc` (X-macros, uma linha por opcode). O `gen_mxops.py` citado no
  arquivo não existe no disco nem no repo: as listas passam a ser a fonte. Dump de enum, nomes, 280 padrões e 2 milhões
  de decodificações idêntico ao do header antigo.
- [x] **`ui/gfx_options.c` separado** (623 → 271, 2026-12-01): leitor das opções em `gfx_options.c`, texto padrão do
  `graphics.ini` (byte a byte, o `gfx_ini_refresh` compara com ele) em `gfx_options_default.c`, edição do arquivo
  (`gfx_ini_get`, `gfx_ini_refresh`, `gfx_ini_write_key`) em `gfx_options_ini.c`. Harness de 5 cenários (arquivo
  ausente, customizado + 3 `gfx_option_set`, perfil low, refresh de arquivo velho, aspect auto): struct, saída,
  ambiente e arquivos gravados idênticos ao original.
- [x] **`nn/nntime.c` separado** (586 → 61, 2026-12-01): imports em `nntime.c`; `nntime_tz.c`, `nntime_winzone.c`,
  `nntime_rule.c`, contrato `nntime_internal.h`. O `nntime_selftest` (nunca chamado, regra 5.5) virou
  `tests/nntime/tztest.c`: compilado com mingw e rodado no wine (142 zonas, 22,5 milhões de conversões), saída
  idêntica ao original com e sem `WT_TZDIR`.
- [ ] **3 arquivos acima do teto de 450 linhas** (contagem de 2026-11-29, agora acusada pelo `audit.sh`):
  `cxx/clib.c` (497), `cvk/cvk_fg.c` (488), `cvk/cvk_buf.c` (454).
- [ ] **Headers com implementação inline**: `cvk/cvk_internal.h` (136 > 120), além de `plat/plat_posix_{memory,time,crt}.h` (inline curto de hot path)
  e `core/rt_ext.h` (356) — mover o corpo para `.c`, deixando no header só declarações.
- [ ] **20 arquivos entre 351 e 450 linhas** (acima da meta ideal de 350, dentro do teto): listados na etapa 4/8.
- [ ] `src/runtime/` segue fora da checagem de compactação (Regra 1): 240 ocorrências do padrão, quase todas em
  código upstream e tabelas `switch/case`; incluir exige allowlist própria para não gerar falsos avisos.

### Sala limpa e governança (levantado em 2026-11-29)
- [x] **Quatro arquivos derivados do dump saíram do git** (2026-12-07) — `core/image_layout.h`, `nvn/nvn_devinfo.h`,
  `nvn/nvn_sdk_addrs.h` e `nn/sdkdata.c` eram byte-idênticos aos de `src/runtime/gen/` (gitignored) e foram removidos;
  `build_game.py` compila `gen/sdkdata.c`. Rebuild forçado dos 11 includers, `audit.sh` e `sdk_test.sh` verdes.
  Pendente: as cópias seguem no **histórico** do git até um `git filter-repo` antes de publicar.
- [x] **Duas fontes de verdade no mesmo binário**: resolvido pelo item acima — todos os includes caem em `gen/`.
- [ ] **`src/runtime/gen/` não tem gerador no repositório**: só `tools/lifter/sdklift.py` escreve `nvn_sdk_addrs.h`;
  `image_layout.h`, `nvn_devinfo.h`, `sdkdata.c` e `sdklift_gen.c` vinham do `make_gen.py`/`wtbuild` ausentes. Um
  clone limpo não compila até isso voltar ao pipeline.
- [ ] `UPSTREAM.md` e `split/README.md` citam `tools/wtbuild` (Rust) e `cargo test`, ausentes do repositório; o
  build real é `tools/build/build_game.py`. Há também dois `AGENTS.md` no caminho com regras conflitantes
  (`extra/` x `src/runtime/`).

---

## 4. Matriz de Progresso Atualizada

| Módulo | Status | Descrição |
|---|---|---|
| **Governança & Sala Limpa** | 🟢 Concluído | Políticas definidas, isolamento git implementado |
| **Arquitetura & Especificação** | 🟢 Concluído | Levantamento de interfaces e estrutura de diretórios |
| **Verificador de Dump & NSO2ELF** | 🟢 Concluído | Validador SHA-256 e conversor LZ4 |
| **Lifter AArch64 → C** | 🟢 Concluído | Geração de unidades modulares C |
| **Runtime Horizon OS (HLE)** | 🟢 Concluído | SVCs, threads, VFS e logging estruturado |
| **Renderer Vulkan 1.3** | 🟢 Concluído | NVN Bootstrap, Shaders SPIR-V e buffers |
| **Pipelines sem compilação no jogo** | 🟢 Concluído | Pipeline library + warm-up, assíncrono como alternativa |
| **Ritmo de quadros (Wayland)** | 🟢 Concluído | MAILBOX no lugar de FIFO; geração de quadros ainda pendente |
| **Engasgo de texturas na entrada de área** | 🟡 Pendente | Próximo alvo de desempenho |
| **Upscalers temporais (FSR 3 / FSR 4 / DLSS)** | 🟡 Experimental | FSR 3.1 funcional; FSR 4 e DLSS não testados |
| **Limites de linhas do AGENTS.md** | 🔴 Em dívida | `audit.sh` varre `src/runtime/`; 10 arquivos > 450, 1 contrato > 120 e 20 na faixa 351–450 registrados como aviso |
| **Perfil Low-VRAM (ASTC→BC7)** | 🟢 Concluído | Mapeamento para suporte a GPUs de 2 GB |
| **Mini-SDK C++20 (.hpp + .cpp)** | 🟢 Concluído | Biblioteca modular nativa `libcereza_sdk.a` |
| **Mini-SDK: Estado de Jogo (Fase 7)** | 🟢 Concluído | F0–F5 + validação no jogo real; pendente apenas a rota com dano determinístico |
| **Sistema de Logs (Launcher & Software)** | 🟢 Concluído | Níveis de log, arquivo persistente e monitor na UI |
| **Validação Empírica Anti-Regressão** | 🟢 Concluído | Suíte de testes `sdk_test.sh`, `audit.sh` e rotas de QA determinísticas |
| **Launcher Gráfico (PyQt6)** | 🟢 Concluído | Interface com controle total e monitoramento |
| **Port nativo Windows (LLVM-MinGW)** | 🟡 Em andamento | Fase 8: 8.2/8.3/8.4/8.8 ✅; faltam 8.1 (deps), 8.5/8.5a (POSIX), 8.6 (launcher), 8.7 (QA), 8.8a (validação); hoje só ELF |
| **Release automatizado (tag → GitHub Releases)** | 🟢 Concluído | `.github/workflows/release.yml` publica kit limpo (`package_release_kit.py`: só arquivos versionados + LEIA-ME) e source zips ao empurrar tag `v*`; nenhum binário derivado de dump é distribuído (BYOG) |
