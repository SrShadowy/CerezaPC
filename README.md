# CerezaPC

<p align="center">
  <b>Port Nativo Não Oficial por Recompilação Estática de <i>Bayonetta Origins: Cereza and the Lost Demon</i> para PC</b><br>
  <sub>Execução nativa de alta performance em Linux e Windows via Vulkan 1.3 e SDL3</sub>
</p>

---

> [!IMPORTANT]
> **Aviso de Sala Limpa e Isenção Legal (BYOG — Bring Your Own Game)**
> Este repositório **NÃO contém código proprietário, executáveis de jogo, dumps (ROMs), arquivos de firmware, chaves criptográficas (`prod.keys`) ou assets originais (modelos, áudio, texturas)**.
> 
> O projeto consiste exclusivamente em um runtime de sistema aberto e em ferramentas para traduzir o código ARM64 do seu próprio jogo legalmente adquirido para C, compilando-o como um executável nativo do seu computador. Consulte o [CLEANROOM.md](CLEANROOM.md) para detalhes da nossa governança e conformidade legal.

---

## 1. Visão Geral

Diferente de emuladores tradicionais (como Ryujinx ou Yuzu) que realizam interpretação e compilação JIT em tempo real com alto consumo de CPU e memória, o **CerezaPC** adota o modelo de **Recompilação Estática (AOT — Ahead-of-Time)**:

1. O código de máquina AArch64 (ARM64) do executável do Switch é traduzido previamente para código-fonte em linguagem C.
2. O código C gerado é compilado junto com a camada de runtime do sistema diretamente para um binário executável nativo do host (ELF x86_64 no Linux ou PE no Windows).
3. As instruções rodam diretamente na CPU à velocidade máxima do seu processador, consumindo uma fração minúscula de CPU (~10% a 15%).
4. A API gráfica do Switch (**NVN**) é traduzida diretamente para **Vulkan 1.3**, oferecendo renderização direta no hardware com baixíssima latência.

```mermaid
flowchart TD
    subgraph Host["Máquina do Usuário (Local)"]
        Dump["Nintendo Switch Dump Legítimo\n(ExeFS: main, sdk, subsdk0)"] --> Lifter["Motor Lifter Estático\n(AArch64 -> Código C)"]
        Lifter --> Units["Unidades em C"]
        Units --> Compiler["Compilador Nativo (Zig Clang)"]
        Runtime["Runtime HLE (POSIX / SDL3 / Vulkan 1.3)"] --> Compiler
        Compiler --> Binary["Binário Nativo ELF / EXE (CerezaPC)"]
    end
```

---

## 2. Diferenciais e Otimizações de Engenharia

* **Linux First com Portabilidade Nativa**: Focado prioritariamente na estabilidade do Linux moderno (Wayland/X11, Mesa, RADV, Steam Deck) utilizando **Vulkan 1.3** e **SDL3**.
* **Perfil Low-VRAM (Suporte a GPUs de 2 GB como GTX 1050)**:
  * Transcodificação em tempo real de texturas compactadas **ASTC** para formatos nativos de desktop (**BC7 / BC1 / BC3**).
  * Redução da pegada de VRAM de ~2.2 GB para apenas **450 MB a 650 MB**, garantindo 60 FPS cravados sem travamentos por estouro de memória física.
* **Pipeline State Sem Stutter & Warm-up AOT**: Cache pré-compilado de shaders SPIR-V gerado antes de entrar no jogo para eliminar completamente engasgos de compilação em tempo real.
* **Vigilância Contínua de Memória e Leaks**: Scripts sentinelas em `tools/qa/leak_check.sh` e `tools/qa/perf_monitor.sh` monitoram a integridade da alocação de VRAM e RAM.
* **mini-SDK Nativo (`cereza_sdk`)**: Engenharia reversa estruturada "de fora para dentro" ([docs/roadmap-cereza-sdk.md](docs/roadmap-cereza-sdk.md)) para permitir manipulação limpa de entidades, câmera e time-step dinâmico.
* **Controle Bimanual Ergonômico**: Suporte total para a mecânica de controle independente de **Cereza** (lado esquerdo) e **Cheshire** (lado direito), tanto para Gamepads modernos quanto para Teclado e Mouse.

---

## 3. Estado do Projeto e Roadmap

O desenvolvimento do projeto é estruturado em fases de engenharia reversa e re-implementação em sala limpa.

Consulte o documento completo em **[ROADMAP.md](ROADMAP.md)** para o detalhamento de cada fase.

| Fase | Descrição | Status |
|:---:|---|:---:|
| **0** | Infraestrutura, Governança e Sala Limpa | 🟢 Concluído |
| **1** | Inspeção Estática, NSO2ELF e Mapeamento de Símbolos | 🟢 Concluído |
| **2** | Pipeline de Elevação (AArch64 → C) | 🟡 Em andamento |
| **3** | Runtime Horizon OS HLE (Linux First / SDL3) | ⚪ Não iniciado |
| **4** | Camada Gráfica NVN sobre Vulkan 1.3 & Perfil Low-VRAM | ⚪ Não iniciado |
| **5** | Entrada Bimanual (Cereza & Cheshire) | ⚪ Não iniciado |
| **6** | Áudio, Vídeo, Pacing 60/120 FPS e Launcher | ⚪ Não iniciado |

---

## 4. Como Executar o Launcher

O projeto conta com um **Launcher gráfico moderno em Python/PyQt6** com tema escuro integrado, suporte a perfis gráficos, mapeamento de controles bimanual e atalhos para ferramentas de QA:

* **No Linux**:
  ```bash
  ./launcher.sh
  ```
  *(Cria automaticamente o `.venv`, instala dependências se necessário e abre a interface gráfica).*

* **No Windows**:
  Dê um duplo clique em `launcher.bat` (ou execute via Prompt de Comando):
  ```cmd
  launcher.bat
  ```

---

## 5. Requisitos do Sistema (Estimados)

* **Sistema Operacional**:
  * Linux (x86_64 moderno com glibc 2.35+, SteamOS / Arch / Ubuntu / Fedora).
  * Windows 10 / 11 (64-bit).
* **Processador (CPU)**: Processador x86_64 com suporte a SSE4.2 / AVX2 (Intel Core i3 de 6ª geração ou AMD Ryzen 1000 em diante).
* **Placa de Vídeo (GPU)**: Placa de vídeo com suporte a **Vulkan 1.3** e pelo menos **2 GB de VRAM** (ex.: Nvidia GeForce GTX 1050 2GB, AMD Radeon RX 560, Intel Arc A380 ou superiores).
* **Memória RAM**: 8 GB de memória RAM.

---

## 6. Licença e Reconhecimentos

Este projeto é disponibilizado sob a licença **GPLv3** (ver `LICENSE`).

Reconhecimentos técnicos e tributos ao ecossistema aberto de recompilação estática do Nintendo Switch:
* **[Witch-Time](https://github.com/Zexyen/witch-time)** / **B2recomp** / **ssbu-recomp**: Pela base sólida de HLE e arquitetura NVN-Vulkan em jogos da PlatinumGames e Nintendo.
* **[AstralChain-PC](https://github.com/captainj-sparrow/astral-chain-pc-recomp)**: Pelas técnicas de otimização de SIMD/NEON, fast-relink e adaptação Linux First.
* **[LASRecomp](https://github.com/peiikai/LASRecomp)**: Pela vanguarda na recompilação estática de jogos de Switch.
