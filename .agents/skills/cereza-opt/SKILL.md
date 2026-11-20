---
name: cereza-opt
description: >
  Agente de teste automatizado, otimização de performance, diagnóstico de gargalos
  e construção de mini-SDK limpo para CerezaPC (Linux First), com foco em fluidez absoluta
  sem engasgos, pré-compilação AOT de shaders, vigilância de memory leaks e garantia de
  baixo consumo de hardware (VRAM < 1 GB para GPUs como GTX 1050 2GB).
---

# Cereza-Opt — Agente de Otimização, Diagnóstico e mini-SDK (Linux First)

Este skill é acionado quando a tarefa demandar:
1. **Medição de Performance**: Diagnosticar se o jogo está pesado, identificar onde e por que está pesado, e propor melhorias diretas.
2. **Eliminação de Engasgos (Zero Stutter)**: Assegurar que 100% dos shaders e pipelines gráficos sejam pré-compilados (*Warm-up AOT*) antes do gameplay.
3. **Vigilância de Memória e Leaks**: Auditar o consumo de RAM e VRAM em tempo real, garantindo que a pegada de VRAM permaneça sob o teto de 1 GB físico (ideal para placas de 2 GB como a GTX 1050) e sem vazamentos de memória.
4. **Construção do mini-SDK Limpo (`cereza_sdk`)**: Mapear de forma limpa "de fora para dentro" os endereços virtuais, structs e estados internos do motor PlatinumGames (Cereza, Cheshire, Câmera, Delta Time, HUD) sem conter código proprietário.

---

## 1. Princípios Fundamentais de Otimização

1. **Correção Cirúrgica e Pragmatismo (`/ponytail`)**:
   - O melhor código é o menor código que resolve o gargalo por completo.
   - Proibidas fábricas, wrappers redundantes ou camadas especulativas.
   - Qualquer atalho de performance temporário deve conter: `// shortcut: <limite>, <quando atualizar>`.
2. **Perfil Low-VRAM Rígido (Meta GTX 1050 2GB)**:
   - A meta arquitetural do projeto é rodar a **60 FPS cravados a 1080p consumindo menos de 800 MB de VRAM**.
   - Toda textura ASTC deve ser transcodificada para **BC7** (alta fidelidade) ou **BC1/BC3** (albedo comum). Nenhuma textura ASTC de grande porte deve permanecer como RGBA8 bruto descompactado na VRAM.
3. **Compilação Prévia Total de Shaders (Warm-up AOT)**:
   - Nenhuma chamada `vkCreateGraphicsPipelines` síncrona é tolerada dentro do frame de renderização ativo.
   - Todos os shaders Maxwell traduzidos para SPIR-V devem ser catalogados e pré-aquecidos na inicialização da aplicação.
4. **Código Pequeno, Modular e Sem Números Mágicos**:
   - Módulos em `src/`: ideal **≤ 350 linhas**, teto máximo **≤ 450 linhas**.
   - Constantes nomeadas via `constexpr`, `enum` ou `#define`.
   - Proibido compactar blocos de código > 4 linhas.

---

## 2. Runbook de Diagnóstico de Gargalos: "Onde e Por Que Está Pesado?"

Ao analisar uma lentidão ou queda de framerate, execute o seguinte roteiro sistemático:

```mermaid
flowchart TD
    Start["Identificar Queda de Performance"] --> CheckFPS["1. Medição de Frametime (ms)"]
    CheckFPS --> IsSpike{"O problema é pico pontual (stutter)\nou queda contínua?"}
    
    IsSpike -->|"Pico / Engasgo Pontual"| StutterPath["Auditar Shaders e Pipeline\n- Shader compilation ao vivo?\n- Falha de cache SPIR-V?\n- I/O síncrono de RomFS?"]
    IsSpike -->|"Queda Contínua (Low FPS)"| BottleneckPath["2. Isolar Gargalo Principal"]
    
    BottleneckPath --> CheckCPU{"CPU em 100% ou\nThread de Render travada?"}
    CheckCPU -->|"Sim (CPU Bound)"| CPUBound["Gargalo de CPU\n- Sincronização excessiva (futex/mutex)?\n- Laços de polling em guest threads?\n- Excesso de dispatch de comandos?"]
    CheckCPU -->|"Não (CPU baixa)"| CheckVRAM{"VRAM próxima ou\nacima de 1.8 GB?"}
    
    CheckVRAM -->|"Sim (VRAM Thrashing)"| VRAMBound["Estouro de Memória de Vídeo\n- Texturas ASTC não compactadas em RGBA8?\n- Paging pelo barramento PCIe?\n- Memory leak em Texture Pool?"]
    CheckVRAM -->|"Não"| GPUBound["Gargalo de GPU\n- Compute shaders de pós-processamento?\n- Resolução interna excessiva?\n- Barreiras de memória Vulkan redundantes?"]
```

### Passo A: Diagnóstico de CPU Bound
* **Sintoma**: CPU alta em 1 núcleo enquanto a GPU opera com folga (< 70%).
* **Causa Raiz Comum**:
  1. *Spin-locks desnecessários* em threads de guest esperando sincronização de frames (`extra_plat_sleep_until_ns`).
  2. *Sincronização de Horizon IPC*: mutexes bloqueantes em chamadas de serviço HLE (`nn::os::WaitEvent`).
* **Ação Corretiva**: Substituir esperas ativas por primitivas POSIX com suspensão real (`pthread_cond_timedwait` ou `futex`).

### Passo B: Diagnóstico de Shader Stutter (Engasgos de 50ms a 300ms)
* **Sintoma**: Framerate médio alto (60 FPS), mas ocorrem travamentos curtos ao entrar em novas salas ou usar novas habilidades da Cereza/Cheshire.
* **Causa Raiz**: O driver Vulkan está compilando um pipeline gráfico novo em tempo de submissão do frame.
* **Ação Corretiva**:
  1. Inspecionar o log de pipelines não cacheados.
  2. Adicionar os hashes dos novos shaders ao banco de dados estático `pipeline_variants.bin`.
  3. Garantir que a rotina `cereza_gpu_warmup()` compile esses pipelines na tela de carregamento.

### Passo C: Diagnóstico de VRAM Bound e Memory Thrashing (Gargalo GTX 1050)
* **Sintoma**: O jogo começa liso a 60 FPS, mas após 5 a 10 minutos o framerate desaba para 15-20 FPS com travamentos contínuos.
* **Causa Raiz**:
  1. Texturas sendo enviadas como RGBA8 puro, estourando os 2 GB da GTX 1050.
  2. O driver da Nvidia começou a enviar texturas pela PCIe para a RAM do sistema.
* **Ação Corretiva**:
  1. Ativar o transcodificador ASTC → BC7 no `textures.c`.
  2. Descarregar texturas não utilizadas através de um coletor de recursos (*LRU cache*) caso o teto de 800 MB de VRAM seja atingido.

---

## 3. Vigilância de Memory Leaks

Para prevenir vazamentos de memória (RAM e VRAM):
1. **Auditoria de Heap**: Monitorar a métrica `VmRSS` e `VmSize` em `/proc/<pid>/status`. O crescimento contínuo de memória após a inicialização da fase indica leak em estruturas do runtime.
2. **Auditoria de Pools NVN**: Monitorar o descritor `nvnMemoryPool`. O pool do jogo deve ter tamanho fixo mapeado na inicialização; alocações dinâmicas de host que não liberam memória devem ser interceptadas via `leak_check.sh`.

---

## 4. Metodologia do mini-SDK Limpo (`cereza_sdk`) — De Fora para Dentro

A construção do SDK nativo do jogo segue a estratégia comprovada: **rastrear de fora para dentro**.

```
[1. Fronteira Externa Controlada]
    ├── HID Shared Memory (Leitura de analógicos da Cereza e Cheshire)
    ├── NVN/Vulkan Draw Call (Buffers de vértices da UI e HUD)
    └── Monotonic Timer (Delta time de frame do sistema)
             │
             ▼
[2. Rastreamento Estático e Watchpoints]
    ├── Watchpoint em memória: quem lê a struct de input do Joy-Con esquerdo? -> Cereza Entity!
    ├── Watchpoint em memória: quem lê a struct de input do Joy-Con direito?  -> Cheshire Entity!
    └── Call site do delta de tempo -> TimeManager da PlatinumGames!
             │
             ▼
[3. cereza_sdk (C++20 Header-Only e Limpo)]
    ├── cereza::player     (Posição, estado de animação, magia da Cereza)
    ├── cereza::cheshire   (Transformações elementais, ataques e estado)
    ├── cereza::camera     (Pitch, Yaw, zoom da câmera isométrica)
    └── cereza::time       (Time-step dinâmico para 60/120+ FPS)
```

---

## 5. Ferramental de Automação de QA

Os scripts operacionais residem em `tools/qa/`:

* **Auditoria de Código e Modularidade**:
  ```bash
  ./tools/qa/audit.sh
  ```
* **Monitoramento Contínuo de Performance e Hardware**:
  ```bash
  ./tools/qa/perf_monitor.sh <duracao_segundos>
  ```
* **Sentinela de Detecção de Memory Leaks**:
  ```bash
  ./tools/qa/leak_check.sh <duracao_segundos>
  ```
* **Verificação de Warm-up de Shaders**:
  ```bash
  ./tools/qa/shader_warmup_check.sh
  ```
