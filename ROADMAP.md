# Roadmap Técnico — CerezaPC

Planejamento arquitetural e técnico para a implementação do port nativo de **Bayonetta Origins: Cereza and the Lost Demon** (Nintendo Switch, 2023) para PC (Linux & Windows), baseado em **recompilação estática (AOT)** e renderização direta **Vulkan 1.3 + SDL3**.

---

## 1. Visão Geral e Alvos Arquiteturais

| Componente | Nintendo Switch Original | CerezaPC (Port Nativo) |
|---|---|---|
| **CPU / Arquitetura** | ARM Cortex-A57 (ARMv8-A AArch64) @ 1.02 GHz | Tradução estática AOT (AArch64 → C) executada nativamente em x86_64 / ARM64 host |
| **API Gráfica** | NVN (Nvidia Maxwell Tegra X1) | **Vulkan 1.3** direto (com transcodificação ASTC → BC7/DXT para GPUs de 2 GB de VRAM como GTX 1050) |
| **Sistema Operacional** | Horizon OS Microkernel (Nintendo Switch) | Camada HLE nativa em C / C++20 sobre **POSIX / Linux First** e Windows |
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

## 3. Pendências Conhecidas

### Desempenho
- [x] **Anti-teleporte nas primeiras cenas + telemetria fora do frame** (2026-11-29, `logs/game.log`):
  um hitch de 137..1292 ms fazia `apply_real_time_frame_step()` entregar `step=2.0` (2 ticks de
  16,67 ms num único quadro) e a personagem saltar; o caminho `real_step` agora é limitado a
  **1 tick** (`TIME_REAL_STEP_MAX`), preservando o clamp `2.0` das rotas `WT_PLAY`/`WT_REC`.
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
- [ ] **A lógica do jogo quebra acima de 90 fps.** O relógio original só entrega passo de 1 a 2 (0,5 nas cenas de 30 fps no modo 60 do jogo); acima de 60 fps o port entrega passos menores (0,333 a 90, 0,25 a 120, 0,208 a 144). A 30, 60 e 90 nada acontece; a 120 e 144 aparecem: a Jeanne pisca/dá trancos no prólogo e chega a **cair do muro**, a Cereza falha em degraus altos. Não é determinístico (a rota `Jeanne` gravada a passo fixo caiu ao gravar e não cai ao repetir), e nenhum consumidor do passo foi isolado (`docs/re_notes.md`).
- [ ] **Contorno atual: "Animação em ticks inteiros"** (`WT_INT_STEP`): lógica a 60 Hz (tick de 0,5 nas cenas de 30 fps), botões só nos ticks (`nnhid_tick.c`). Corrige as animações, mas a imagem fica com conteúdo de 60 e os QTEs ainda soam/parecem estranhos na última etapa.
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
- [ ] **10 arquivos acima do teto de 450 linhas** (contagem de 2026-11-29, agora acusada pelo `audit.sh`):
  `nvn/mx_ops.h` (854), `nn/nnfontll.c` (832), `nn/os_threads.c` (785),
  `audio/nnaudio.c` (775), `ui/gfx_options.c` (623), `nn/nntime.c` (586), `cxx/clib.c` (497), `cvk/cvk_fg.c` (488),
  `plat/plat.h` (461), `cvk/cvk_buf.c` (454).
- [ ] **Headers com implementação inline**: `cvk/cvk_internal.h` (136 > 120), além de `plat/plat.h`, `nvn/mx_ops.h`
  e `core/rt_ext.h` (356) — mover o corpo para `.c`, deixando no header só declarações.
- [ ] **20 arquivos entre 351 e 450 linhas** (acima da meta ideal de 350, dentro do teto): listados na etapa 4/8.
- [ ] `src/runtime/` segue fora da checagem de compactação (Regra 1): 240 ocorrências do padrão, quase todas em
  código upstream e tabelas `switch/case`; incluir exige allowlist própria para não gerar falsos avisos.

### Sala limpa e governança (levantado em 2026-11-29)
- [ ] **Quatro arquivos derivados do dump estão versionados** — `core/image_layout.h`, `nvn/nvn_devinfo.h`,
  `nvn/nvn_sdk_addrs.h` e `nn/sdkdata.c` (os três primeiros com o aviso `do not edit, never publish`) —
  byte-idênticos aos de `src/runtime/gen/`, que é gitignored. `runtime/split/` + `core/wt_tables.c` já são o
  caminho que não depende do dump.
- [ ] **Duas fontes de verdade no mesmo binário**: includes com aspas em `core/` resolvem a cópia commitada,
  enquanto `nn/`, `cxx/` e `movie/` resolvem a de `gen/`; regenerar de outro dump diverge silenciosamente.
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
