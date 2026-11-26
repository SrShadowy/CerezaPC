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
  - Isolamento de estado e fatiamento modular dos hooks em `src/hooks/` (`hooks_input`, `hooks_timing`, `hooks_debug`, `hooks_geo`, `hooks_gfx`, `hooks_ui_aspect`, `hooks_ui_options`, todos ≤ 350 linhas).
  - Cascas finas nos shims (`game_shim.c`, `game_shim_eh.c` ≤ 300 linhas).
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
- [x] **Motor `cvk` próprio, independente do Eden** (`src/runtime/cvk/`, `renderer = cereza`): M0 estrutura ✅, M1 device/swapchain/clear/apresentação ✅, M2 texturas/views/samplers/upload/write-watch ✅, M3 shaders/cache/workers/tela de preparação ✅, M4 draws gráficos (título e menus = Eden) ✅, M5 compute e coerência (gameplay = Eden até o portão) ✅, M6 cópias/consultas/0 MISSING ✅, M7 `resolution_scale` + upscaler bilinear plugável + vsync ✅ (FSR pela mesma interface depois), M8 Eden removido ✅; filtros de escala (nearest, bilinear, bicubic, zero_tangent, bspline, mitchell, gaussian, lanczos, area), FSR 1 e anti-aliasing FXAA/SMAA ✅. Próximo: FSR 2/3 temporal (vetores de movimento pelo tradutor).

---

### Fase 5: Mini-SDK Limpo (`cereza_sdk`) & Validação Empírica (C++20)
- [x] **Arquitetura Modular (.hpp + .cpp)**:
  - Divisão estrita de headers de interface (`.hpp`) e arquivos de implementação (`.cpp`) em `SDK/core/`, `SDK/gameplay/`, `SDK/graphics/`, `SDK/storage/`.
  - Construção de biblioteca estática `build/libcereza_sdk.a` via `tools/build/build_sdk.sh` e CMake.
- [x] **Sistema de Logs Estruturado**: Módulo nativo `cereza::log` com níveis e callbacks.
- [x] **Engenharia Reversa Empírica (Anti-Regressão)**:
  - Bateria completa de testes em `tools/qa/sdk_test.cpp` e script automatizado `tools/qa/sdk_test.sh`.
  - 100% de cobertura de ABI (`static_assert`), vetores, memória virtual guest (`GMemPtr`), delta-time, Cereza, Cheshire, câmera isométrica e deadzones bimanual.

---

### Fase 6: Launcher Gráfico e Experiência do Desenvolvedor/Jogador
- [x] **Launcher PyQt6 com Tema Escuro**: Abas Jogar, Gráficos, Controles, Ferramentas & QA e Logs do Sistema.
- [x] **Imagens dos botões por dispositivo** (`src/runtime/prompts_cz.c`): PlayStation, Xbox ou as teclas do teclado, ao vivo;
  opção "Imagens dos botões" no menu F1 (Input) e na aba Controles, que também edita as teclas e o mouse do `[keyboard]`.
- [x] **Logging Centralizado no Launcher**:
  - Módulo `launcher/core/logger.py` com níveis `DEBUG`, `INFO`, `WARNING`, `ERROR`, `CRITICAL`.
  - Gravação persistente em `logs/launcher.log`.
  - Exibição com colorização em tempo real na aba "Logs do Sistema" e barra de status.

---

## 3. Matriz de Progresso Atualizada

| Módulo | Status | Descrição |
|---|---|---|
| **Governança & Sala Limpa** | 🟢 Concluído | Políticas definidas, isolamento git implementado |
| **Arquitetura & Especificação** | 🟢 Concluído | Levantamento de interfaces e estrutura de diretórios |
| **Verificador de Dump & NSO2ELF** | 🟢 Concluído | Validador SHA-256 e conversor LZ4 |
| **Lifter AArch64 → C** | 🟢 Concluído | Geração de unidades modulares C |
| **Runtime Horizon OS (HLE)** | 🟢 Concluído | SVCs, threads, VFS e logging estruturado |
| **Renderer Vulkan 1.3** | 🟢 Concluído | NVN Bootstrap, Shaders SPIR-V e buffers |
| **Perfil Low-VRAM (ASTC→BC7)** | 🟢 Concluído | Mapeamento para suporte a GPUs de 2 GB |
| **Mini-SDK C++20 (.hpp + .cpp)** | 🟢 Concluído | Biblioteca modular nativa `libcereza_sdk.a` |
| **Sistema de Logs (Launcher & Software)** | 🟢 Concluído | Níveis de log, arquivo persistente e monitor na UI |
| **Validação Empírica Anti-Regressão** | 🟢 Concluído | Suíte de testes `sdk_test.sh` e `audit.sh` (100% verde) |
| **Launcher Gráfico (PyQt6)** | 🟢 Concluído | Interface com controle total e monitoramento |
