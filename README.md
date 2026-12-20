<p align="center">
  <img src="docs/images/cerezapc_banner.jpg" alt="CerezaPC — Native PC Static Recompilation" width="880">
</p>

# CerezaPC

<p align="center">
  <b>Port Nativo Não Oficial por Recompilação Estática de <i>Bayonetta Origins: Cereza and the Lost Demon</i> para PC</b><br>
  <sub>Execução nativa de alta performance em <b>Linux</b> via Vulkan 1.3 e SDL3 — Windows nativo em preparação (Fase 8)</sub>
</p>

> [!NOTE]
> **Status de plataforma**: hoje o build gera **apenas ELF/Linux**. O alvo nativo Windows/PE
> (`--windows`, LLVM-MinGW) está planejado na [Fase 8 do ROADMAP.md](ROADMAP.md); o
> `launcher.bat` abre a interface, mas ainda não há `cereza-game.exe`. As menções a Windows
> neste documento indicam o **alvo**, não uma entrega disponível.

---

> [!IMPORTANT]
> **Aviso de Sala Limpa e Isenção Legal (BYOG — Bring Your Own Game)**
> Este repositório **NÃO contém código proprietário, executáveis de jogo, dumps (ROMs), arquivos de firmware, chaves criptográficas (`prod.keys`) ou assets originais (modelos, áudio, texturas)**.
>
> O **CerezaPC** é um projeto independente e **não é afiliado, patrocinado, endossado ou associado de qualquer forma à PlatinumGames Inc. ou à Nintendo Co., Ltd.**
>
> O projeto consiste exclusivamente em um runtime de sistema aberto e em ferramentas para traduzir o código ARM64 do seu próprio jogo legalmente adquirido para C, compilando-o como um executável nativo do seu computador. Consulte o [CLEANROOM.md](CLEANROOM.md) para detalhes da nossa governança e conformidade legal.

---

## 1. Visão Geral

<p align="center">
  <img src="docs/images/cerezapc_storybook.jpg" alt="Ilustração em estilo livro de contos do CerezaPC" width="760">
</p>

Diferente de emuladores tradicionais (como Ryujinx ou Yuzu) que realizam interpretação e compilação JIT em tempo real com alto consumo de CPU e memória, o **CerezaPC** adota o modelo de **Recompilação Estática (AOT — Ahead-of-Time)**:

1. O código de máquina AArch64 (ARM64) do executável do Switch é traduzido previamente para código-fonte em linguagem C.
2. O código C gerado é compilado junto com a camada de runtime do sistema diretamente para um binário executável nativo do host (ELF x86_64 no Linux; PE no Windows é o alvo da Fase 8, ainda em implementação).
3. As instruções rodam diretamente na CPU à velocidade máxima do seu processador, consumindo uma fração minúscula de CPU (~10% a 15%).
4. A API gráfica do Switch (**NVN**) é traduzida diretamente para **Vulkan 1.3**, oferecendo renderização direta no hardware com baixíssima latência.

```mermaid
flowchart TD
    subgraph Host["Máquina do Usuário (Local)"]
        Dump["Nintendo Switch Dump Legítimo\n(ExeFS: main, sdk, subsdk0)"] --> Lifter["Motor Lifter Estático\n(AArch64 -> Código C)"]
        Lifter --> Units["Unidades em C"]
        Units --> Compiler["Compilador Nativo (Zig Clang)"]
        Runtime["Runtime HLE (POSIX / SDL3 / Vulkan 1.3)"] --> Compiler
        Compiler --> Binary["Binário Nativo ELF (Linux) / PE (Windows, Fase 8)"]
    end
```

---

## 2. Diferenciais e Otimizações de Engenharia

* **Linux First com Portabilidade Nativa**: Focado prioritariamente na estabilidade do Linux moderno (Wayland/X11, Mesa, RADV, Steam Deck) utilizando **Vulkan 1.3** e **SDL3**.
* **Perfil Low-VRAM (Suporte a GPUs de 2 GB como GTX 1050)**:
  * Transcodificação em tempo real de texturas compactadas **ASTC** para formatos nativos de desktop (**BC7 / BC1 / BC3**).
  * Redução da pegada de VRAM de ~2.2 GB para apenas **450 MB a 650 MB**, garantindo 60 FPS cravados sem travamentos por estouro de memória física.
* **Shaders e Pipelines Sem Compilação Durante o Jogo**:
  * Cache em disco dos shaders traduzidos para SPIR-V e uma tela de preparação no primeiro início.
  * **Pipeline library** (`VK_EXT_graphics_pipeline_library`): as partes caras de cada pipeline são compiladas nessa tela; durante o jogo só um *fast link* (< 1 ms), e a versão otimizada entra em segundo plano.
  * O primeiro início leva ~30 s com cache frio; os seguintes, 0,5–2 s. O que a library não cobre é compilado em segundo plano, sem travar o quadro.
* **Ritmo de Quadros Estável no Wayland**: 30 / 60 FPS cravados também em monitores de 144 Hz (o vsync usa MAILBOX no Wayland, sem rasgar a imagem).
* **Vigilância Contínua de Memória e Leaks**: Scripts sentinelas em `tools/qa/leak_check.sh` e `tools/qa/perf_monitor.sh` monitoram a integridade da alocação de VRAM e RAM.
* **Rotas de QA Determinísticas**: `tools/qa/route.sh record|play <nome>` grava uma partida (controle, analógicos e câmera do mouse) sobre uma cópia do save e a repete igual, para medir travadas e comparar capturas antes e depois de cada mudança. As variáveis de ambiente de teste e diagnóstico (capturas, traces, dumps, ritmo) estão em [docs/env_vars.md](docs/env_vars.md).
* **mini-SDK Nativo (`cereza_sdk`)**: Engenharia reversa estruturada "de fora para dentro" ([docs/roadmap-cereza-sdk.md](docs/roadmap-cereza-sdk.md)) para permitir manipulação limpa de entidades, câmera e time-step dinâmico.
* **Controle Bimanual Ergonômico**: Suporte total para a mecânica de controle independente de **Cereza** (lado esquerdo) e **Cheshire** (lado direito), tanto para Gamepads modernos quanto para Teclado e Mouse.

<p align="center">
  <img src="src/resources/shaders.jpg" alt="Ilustração da tela de preparação de shaders (AOT Warm-up)" width="440"><br>
  <sub><i>Ilustração limpa da tela de carregamento inicial de shaders (<code>Preparing shaders</code>)</i></sub>
</p>

---

## 3. Estado do Projeto e Roadmap

O desenvolvimento do projeto é estruturado em fases de engenharia reversa e re-implementação em sala limpa.

Consulte o documento completo em **[ROADMAP.md](ROADMAP.md)** para o detalhamento de cada fase.

| Fase | Descrição | Status |
|:---:|---|:---:|
| **0** | Infraestrutura, Governança e Sala Limpa | 🟢 Concluído |
| **1** | Análise Estática do Dump, NSO2ELF e Mapeamento de Símbolos | 🟢 Concluído |
| **2** | Pipeline de Tradução Estática (AArch64 → C) | 🟢 Concluído |
| **3** | Runtime Horizon OS HLE (Linux First / POSIX / SDL3) | 🟢 Concluído |
| **4** | Camada Gráfica NVN sobre Vulkan 1.3 & Perfil Low-VRAM | 🟢 Concluído |
| **5** | Mini-SDK (`cereza_sdk`) & Validação Empírica | 🟢 Concluído |
| **6** | Launcher Gráfico e Experiência do Jogador | 🟢 Concluído |

O jogo roda do início ao gameplay. O que ainda falta está na seção **Pendências Conhecidas** do [ROADMAP.md](ROADMAP.md); os principais pontos são o engasgo de texturas ao entrar numa área nova, a geração de quadros no Wayland, os upscalers FSR 4 / DLSS (não testados) e testes em GPUs NVIDIA.

---

## 4. Como Executar o Launcher

O projeto conta com um **Launcher gráfico em Python/PyQt6** com tema de livro de histórias, em português e inglês:

* **Jogar**: estado da instalação, conversão do dump (NSO → ELF) e o botão Iniciar.
* **Gráficos** e **Controles**: as opções do `graphics.ini` e do `controllers.ini` (teclas, mouse na câmera, imagens dos botões).
* **Preparativos**: MangoHud, GameMode, Gamescope, variáveis de ambiente e idioma.
* **Crônica do Jogo** e **Diário**: o `logs/game.log` em tempo real e o registro do próprio launcher.
* **Ferramentas**: testes do SDK, auditoria e monitor de hardware.
* **Desenvolvimento**: lista as rotas de QA gravadas, grava uma nova com nome e repete uma existente.

* **No Linux**:
  ```bash
  ./launcher.sh
  ```
  *(Cria automaticamente o `.venv`, instala dependências se necessário e abre a interface gráfica).*

* **No Windows** (somente a interface do launcher, por enquanto):
  Dê um duplo clique em `launcher.bat` (ou execute via Prompt de Comando):
  ```cmd
  launcher.bat
  ```
  O botão **Jogar** ainda procura `build/cereza-game` (ELF). Para jogar hoje, use Linux
  ou WSL2; o executável `cereza-game.exe` depende da [Fase 8](ROADMAP.md).

---

### 4.1 Releases automáticos (tag → GitHub Releases)

Ao empurrar uma tag `v*` (ex.: `git tag v0.9.0 && git push origin v0.9.0`), o workflow
[`.github/workflows/release.yml`](.github/workflows/release.yml) publica na Release da tag um
**kit limpo** (`CerezaPC-kit-<tag>.zip` + `.sha256`, gerado por
`tools/build/package_release_kit.py`) e os source zips que o GitHub cria automaticamente.

O kit contém somente arquivos versionados — código, launcher, ferramentas, exemplos de config e
docs — e uma `LEIA-ME.txt` com o passo a passo de build local. **Não contém nenhum binário do jogo**:
por BYOG/CLEANROOM, cada pessoa gera `game.so`/`game.dll` e `cereza-game` na própria máquina com o
**dump dela** (`python3 tools/build/build_game.py` no Linux, `build_windows.bat` no Windows). O
runtime linka `game_bind` do `libgame.so`, então não existe um executável "limpo" que possa ser
publicado e depois carregar o binário de outra pessoa.

O job roda em runner padrão do GitHub e nem precisa de dump: o script valida a sala limpa via
`git ls-files` e rejeita a tag se algum arquivo proibido (.elf, .nso, .keys, .dll, .exe, etc.)
estiver versionado.

---

## 5. Requisitos do Sistema (Estimados)

* **Sistema Operacional**:
  * Linux (x86_64 moderno com glibc 2.35+, SteamOS / Arch / Ubuntu / Fedora).
  * Windows 10 / 11 (64-bit) — **planejado**, Fase 8 (ainda sem binário PE).
* **Processador (CPU)**: Processador x86_64 com suporte a SSE4.2 / AVX2 (Intel Core i3 de 6ª geração ou AMD Ryzen 1000 em diante).
* **Placa de Vídeo (GPU)**: Placa de vídeo com suporte a **Vulkan 1.3** e pelo menos **2 GB de VRAM** (ex.: Nvidia GeForce GTX 1050 2GB, AMD Radeon RX 560, Intel Arc A380 ou superiores).
* **Memória RAM**: 8 GB de memória RAM.

---

## 6. Licença e Créditos

Este projeto é disponibilizado sob a licença **GPL-3.0-or-later** (consulte [LICENSE](LICENSE) e [NOTICE.md](NOTICE.md)).

### Ecossistema de Recompilação Estática e HLE
* **[AstralChain-PC](https://github.com/SrShadowy/AstralChain-PC)** (*SrShadowy*): Projeto irmão de minha autoria que serviu de base direta para as técnicas de otimização SIMD/NEON portáteis para x86_64, subsistema de *fast-relink* e adaptação nativa **Linux First** (SDL3/POSIX).
* **[Witch-Time](https://github.com/Zexyen/witch-time)** / **[B2recomp](https://github.com/K0NL)**: Arquitetura modular de recompilação, gerenciamento de threads de host, pipeline de opções/NVN e suporte à família de engines da PlatinumGames.
* **[ssbu-recomp](https://github.com/Denkishi/ssbu-recomp)**: Referências de runtime HLE para Horizon OS e decodificação de texturas baseada nas especificações abertas da Khronos.
* **[LASRecomp](https://github.com/peiikai/LASRecomp)**: Pioneirismo e referências abertas na recompilação estática de títulos de Nintendo Switch.
* **[Eden](https://eden-emu.dev/) / suyu / yuzu / Citron** *(GPL-3.0)*: Tabelas abertas de opcodes Maxwell e documentação pública de comportamentos de hardware Tegra X1.

### Bibliotecas, Shaders e Especificações de Terceiros
* **[Khronos Group](https://www.khronos.org/)**: API **Vulkan 1.3**, cabeçalhos `vulkan` / `vk_video` e *Khronos Data Format Specification* (ASTC e BCn).
* **[SDL3 (Simple DirectMedia Layer)](https://libsdl.org/)**: Camada nativa de janela, áudio, entrada bimanual e eventos de sistema.
* **[AMD FidelityFX™ (FSR 1 / FSR 3)](https://gpuopen.com/fidelityfx-superresolution/)**: Shaders e SDK aberto de super-resolução em `src/runtime/third_party/`.
* **[SMAA](https://github.com/iryoku/smaa)** *(Jorge Jimenez et al. — Licença MIT)*: *Enhanced Subpixel Morphological Antialiasing* (`src/runtime/third_party/smaa/`).
* **[stb_truetype](https://github.com/nothings/stb)** *(Sean Barrett)*: Rasterização leve de fontes TrueType para o menu em-tela e tela de preparação de shaders.
* **Tipografia (SIL Open Font License)**: Fontes **Marcellus** e **Source Sans 3** utilizadas no menu de configurações (`pcmenu`) e no Launcher.
* **Toolchain e Launcher**: **Zig / Clang**, **Python 3** e **PyQt6**.

### Isenção de Afiliação e Agradecimento
Este projeto **não possui qualquer vínculo, patrocínio, afiliação ou aprovação** da **PlatinumGames Inc.** ou da **Nintendo Co., Ltd.** Todas as marcas registradas, títulos e personagens originais pertencem exclusivamente aos seus respectivos detentores de direitos.

As imagens e ilustrações utilizadas neste repositório e na documentação são **fan arts e artes geradas por Inteligência Artificial**, produzidas de forma independente para fins ilustrativos e de divulgação do projeto, não constituindo material oficial nem estando vinculadas à proteção de marca ou ativos promocionais das detentoras de direitos.

Ainda assim, fica registrado um agradecimento imenso à **PlatinumGames** pela criação de *Bayonetta Origins: Cereza and the Lost Demon* — uma obra única em direção de arte, narrativa e jogabilidade que inspirou este esforço de preservação digital.


### Utilização de Inteligência Artificial

A inteligência artificial foi utilizada como ferramenta de apoio durante o desenvolvimento do projeto.

Parte do código de teste foi desenvolvida com auxílio de IA. Atividades de QA, análise de código e testes automatizados também contaram com o apoio de **Claude Opus, Gemini 3.8 Flash e Hydrogen**.

No código principal, a IA é utilizada principalmente para:

- Documentação e comentários técnicos;
- Refatoração e reorganização de código;
- Análise de código e apoio à engenharia reversa;
- Revisão de implementações e identificação de possíveis problemas.

As contribuições geradas por IA são revisadas e validadas durante o processo de desenvolvimento, não sendo consideradas automaticamente corretas ou livres de erros.

A IA também é utilizada na criação de recursos visuais. Sempre que possível, priorizo a utilização de fanarts e outras obras existentes, respeitando seus autores e fornecendo os devidos créditos e referências.

### fan art
* [AriaHope](https://x.com/SilentxDespair) -> arte do launcher ([SpeedPaint](https://www.youtube.com/watch?v=M-tAFjG3QS0))
* [Gloom](https://x.com/GloomVTuber) -> [arte da tela de shaders](https://x.com/GloomVTuber/status/1767530773731475828/photo/1)




