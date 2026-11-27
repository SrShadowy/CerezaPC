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

## 3. Pendências Conhecidas

### Desempenho
- [ ] **Envio de texturas na entrada de área**: depois dos pipelines, é o maior engasgo restante (70–136 envios, 83–229 ms, mais ~200 ms esperando a GPU no primeiro quadro da área).
- [ ] **Geração de quadros no Wayland**: ainda em FIFO, provavelmente com o mesmo bloqueio do acquire (~38 ms) que o vsync normal tinha.
- [ ] **Variantes de shader criadas no draw** (atributos inteiros, saídas forçadas): 15–60 por rota não passam pelo warm-up da pipeline library e caem na alternativa assíncrona.
- [ ] **Primeiro início**: a tela de preparação leva ~30 s com cache frio (~6.800 bibliotecas); do segundo início em diante, 0,5–2 s.

### Renderer
- [ ] **Upscalers**: FSR 3.1 experimental; DLSS e FSR 4 experimentais e não testados.
- [ ] **Pipeline library em outros drivers**: testada só no RADV (RX 9070 XT); falta NVIDIA (alvo GTX 1050) e um driver sem a extensão.
- [ ] **Validação Vulkan**: rodar com `VK_LAYER_KHRONOS_validation` (não instalada no ambiente de teste).

### Dívida com o AGENTS.md (limites de linhas)
- [ ] Arquivos acima do teto de 450 linhas: `mx_translate.c` (2105), `nnpad_sdl.c` (1442), `plat_posix.c` (1302), `pcmenu.c` (1233), `nncxxrt.c` (947), `hostrt.c` (911), `mx_ops.h` (854), `nnfontll.c` (832), `os_threads.c` (785), `nnaudio.c` (775), `gfx_options.c` (629), `nntime.c` (586).
- [ ] Headers acima de 120 linhas: `cvk/cvk_internal.h` (130).
- [ ] `tools/qa/sdk_test.cpp` com 365 linhas (único aviso do `audit.sh`).
- [ ] `tools/qa/audit.sh` não acusa a maioria dos casos acima: ampliar a verificação para `src/runtime/`.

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
| **Limites de linhas do AGENTS.md** | 🔴 Em dívida | 12 arquivos acima de 450 linhas, `audit.sh` não acusa |
| **Perfil Low-VRAM (ASTC→BC7)** | 🟢 Concluído | Mapeamento para suporte a GPUs de 2 GB |
| **Mini-SDK C++20 (.hpp + .cpp)** | 🟢 Concluído | Biblioteca modular nativa `libcereza_sdk.a` |
| **Sistema de Logs (Launcher & Software)** | 🟢 Concluído | Níveis de log, arquivo persistente e monitor na UI |
| **Validação Empírica Anti-Regressão** | 🟢 Concluído | Suíte de testes `sdk_test.sh`, `audit.sh` e rotas de QA determinísticas |
| **Launcher Gráfico (PyQt6)** | 🟢 Concluído | Interface com controle total e monitoramento |
