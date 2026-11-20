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
- [ ] Definição do orquestrador de build multiplataforma (suporte a Zig Clang / GCC / Rust).

---

### Fase 1: Análise Estática do Dump e Mapeamento de Interfaces
*Objetivo: Inspecionar o executável legítimo extraído pelo usuário, mapear bibliotecas embutidas e catalogar dependências.*

- [x] **Extração e Descompressão de NSOs**:
  - Conversor limpo implementado em `tools/extract/nso2elf.py` (suporte a LZ4 e validação SHA-256).
  - Conversão validada: `main.elf` (30.8 MB), `sdk.elf` (13.5 MB) e `rtld.elf` (17.8 KB).
- [x] **Identificação da Versão do Nintendo SDK**:
  - **Descoberta Crítica**: O binário `sdk` possui Build ID `357efc19...` e o `rtld` possui Build ID `567cdd4c...`, sendo **100% idênticos aos de Bayonetta 3** (`nnSdk 13.3.2`, `NVN 13.3.2`, `libz 13.3.2`).
  - Total reuso das tabelas de símbolos, HLE handlers e wrappers NVN já mapeados no `Witch-Time`.
- [x] **Mapeamento de Middleware e Formato RomFS**:
  - RomFS super leve: apenas 2.7 GB no total.
  - Formato de pacotes: PlatinumGames `.pkz` com compressão Oodle Kraken (idêntico ao B3).
  - Áudio: Audiokinetic Wwise (bancos `sound_000.pkz` a `sound_017.pkz`).
  - Vídeo: Bink Video 2 (`.bk2`), decodificado estaticamente dentro de `main`.
- [x] **Tabela de Símbolos e Exceções C++**:
  - `DT_NEEDED`: Apenas `nnSdk.nss` (não necessita de `multimedia.nss`).
  - 314 símbolos dinâmicos (295 imports do SDK, 18 exports).
  - Tabela `.eh_frame` presente (tamanho `0x5550c`, compatível com o runtime de exceções DWARF).

---

### Fase 2: Pipeline de Tradução Estática (AArch64 → C)
*Objetivo: Converter todas as instruções de máquina ARM64 para código C nativo legível, divididas em unidades modulares de compilação.*

- [ ] **Motor de Elevação (Lifter)**:
  - Adotar e configurar o motor do lifter (recompilador página a página com páginas de 4 KB).
  - Suporte a chamadas diretas de função (`BL` convertidas para chamadas diretas em C).
  - Suporte a saltos locais dentro da mesma página convertidos em `goto`.
- [ ] **Tratamento de Instruções Específicas**:
  - Instruções de barreira de memória ARM64 (`DMB`, `DSB`, `ISB`) mapeadas para fences atômicas C11.
  - Instruções de ponto flutuante e SIMD NEON mapeadas para vetores x86_64 SSE/AVX ou equivalentes portáteis C.
- [ ] **Geração Modular de Unidades**:
  - Particionar os segmentos executáveis em unidades independentes em C (cerca de 100 a 140 unidades) permitindo compilação paralela com cache de hashes SHA-256 (Fast-Relink).

---

### Fase 3: Runtime Horizon OS HLE (Linux First / POSIX / SDL3)
*Objetivo: Reimplementar em nível de aplicação host todas as chamadas de sistema (SVCs) e serviços da Nintendo que o jogo invoca.*

- [ ] **Kernel e Threads Hóspedes**:
  - Mapear threads do jogo para threads nativas do sistema operacional host com agendamento preemptivo.
  - Implementar sincronização atômica via futex no Linux e primitivas POSIX (`pthread_mutex`, `pthread_cond`).
- [ ] **Sistema de Arquivos Virtual (VFS)**:
  - Montagem do arquivo unificado de RomFS em memória somente leitura (`mmap`).
  - Suporte ao redirecionamento de saves para a pasta local do usuário (`userdata/saves/`).
- [ ] **Serviços de Sistema Fundamentais**:
  - `nn::os`: Timers de alta resolução com `CLOCK_MONOTONIC`, semáforos, filas de mensagens e eventos.
  - `nn::fs`: Operações de leitura assíncrona com buffering de I/O.
  - `nn::time`: Relógio de parede e monotonic ticks.
  - `nn::account`: Perfis locais simulados para saves de usuário.
  - `nn::vi`: Notificações de V-Sync e taxa de atualização de display.

---

### Fase 4: Camada Gráfica NVN sobre Vulkan 1.3 & Perfil Low-VRAM
*Objetivo: Renderizar o jogo diretamente no hardware moderno e garantir 60 FPS cravados inclusive em GPUs com 2 GB de VRAM (GTX 1050).*

- [ ] **Interceptação e Inicialização do NVN**:
  - Interceptar o carregador de inicialização `nvnBootstrapLoader` e conectar à instância Vulkan 1.3 criada sobre a janela SDL3.
- [ ] **Tradução de Shaders Maxwell para SPIR-V**:
  - Descompilação de bytecode Maxwell SASS para GLSL e compilação para SPIR-V via `glslang`.
  - Cache persistente de shaders compilados em disco.
- [ ] **Pipeline State & Redução de Stutter**:
  - Suporte à extensão `VK_EXT_graphics_pipeline_library` para compilação assíncrona de estágios de shaders em GPUs modernas.
  - Criação de banco de dados AOT (`pipeline_variants.bin`) gerado previamente para carregamento sem engasgos.
- [ ] **Perfil Low-VRAM / Pascal (Solução Especial para GTX 1050 2GB)**:
  - **Transcodificador de Texturas**: Transcodificar texturas ASTC do Switch diretamente para formatos de bloco comprimido de desktop (**BC7** para cor de alta fidelidade e **BC1/BC3** para albedo comum).
  - Redução drástica da pegada de VRAM: de ~2.2 GB (RGBA8 descompactado) para **400 MB ~ 650 MB** na VRAM física da GPU, eliminando travamentos por falta de memória.

---

### Fase 5: Subsistema de Entrada Bimanual (Cereza & Cheshire)
*Objetivo: Proporcionar uma jogabilidade perfeita tanto em controles quanto no teclado e mouse.*

- [ ] **Arquitetura de Input Bimanual**:
  - O jogo original desenhou o gameplay para dois Joy-Cons:
    - *Lado Esquerdo*: Controle total da jovem Cereza (analógico esquerdo, magias e ações nos botões esquerdos).
    - *Lado Direito*: Controle total do demônio Cheshire (analógico direito, ataques e formas elementais nos botões direitos).
- [ ] **Mapeamento para Gamepads Convencionais**:
  - Mapear nativamente para qualquer controle moderno (DualSense, Xbox, Switch Pro) via SDL3 Gamepad.
- [ ] **Layout Ergonômico para Teclado + Mouse**:
  - Implementar suporte híbrido configurável:
    - Cereza no `WASD` + teclas de modificação.
    - Cheshire no Mouse (mira/ataque) ou em bloco secundário (`IJKL` / Setas).
  - Gravação de perfis em arquivo INI legível (`config/controllers.ini`).

---

### Fase 6: Áudio, Framerate Dinâmico, Launcher e Polimento
- [ ] **Backend de Áudio SDL3**:
  - Streaming de áudio PCM estéreo / 5.1 com baixa latência via buffer circular de áudio do SDL3.
- [ ] **Reprodução de Vídeos VP9**:
  - Decoder nativo embutido com FFmpeg para alimentar texturas de vídeo sem engasgos nas cutscenes.
- [ ] **Desbloqueio de FPS e Pacing Dinâmico**:
  - Localizar a rotina de time-step do motor da PlatinumGames.
  - Criar patch `.pchtxt` para suporte nativo a 60 FPS / 120 FPS / Taxa de atualização livre sem alterar a velocidade da física do jogo.
- [ ] **Launcher Gráfico & Painel de Configurações**:
  - Launcher leve em C++20 / Qt6 ou ImGui nativo para seleção de resolução interna, escala FSR, modo de janela e configurações gráficas.

---

## 3. Matriz de Progresso

| Módulo | Status | Descrição |
|---|---|---|
| **Governança & Sala Limpa** | 🟢 Concluído | Políticas definidas, isolamento git implementado |
| **Arquitetura & Especificação** | 🟡 Em andamento | Levantamento de interfaces e estrutura de diretórios |
| **Verificador de Dump & NSO2ELF** | ⚪ Não iniciado | Validador SHA-256 e conversor LZ4 |
| **Lifter AArch64 → C** | ⚪ Não iniciado | Geração de unidades de código C |
| **Runtime Horizon OS (HLE)** | ⚪ Não iniciado | SVCs, threads, VFS e saves |
| **Renderer Vulkan 1.3** | ⚪ Não iniciado | NVN Bootstrap, Shaders SPIR-V e buffers |
| **Perfil Low-VRAM (ASTC→BC7)** | ⚪ Não iniciado | Transcodificação para suporte a GPUs de 2 GB |
| **Mapeamento de Entrada Bimanual** | ⚪ Não iniciado | Suporte a Gamepad e Teclado+Mouse |
| **Patch 60/120 FPS Pacing** | ⚪ Não iniciado | Ajuste de delta-time dinâmico no motor |
