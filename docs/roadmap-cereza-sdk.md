# Roadmap Técnico: Mini-SDK Limpo (`cereza_sdk`) — De Fora para Dentro

Este documento estabelece a estratégia de engenharia reversa empírica e a arquitetura para a construção do **`cereza_sdk`** no **CerezaPC** (*Bayonetta Origins: Cereza and the Lost Demon*).

A meta é transformar as dezenas de milhares de funções traduzidas do binário recompilado em um **mini-SDK nativo, limpo e modular em C++20 com interfaces `.hpp` e implementações `.cpp`**, permitindo inspeção de memória, telemetria com níveis de log, otimizações cirúrgicas de performance e desacoplamento do delta de tempo sem quebrar a física do jogo.

---

## 1. Visão Geral: Engenharia Reversa Empírica "De Fora para Dentro"

Tentar mapear o jogo de "baixo para cima" (analisando função por função anônima gerada pelo lifter) é ineficiente.

Por outro lado, o runtime nativo de PC já governa com precisão cirúrgica as **fronteiras externas** do sistema:
1. **Página de Entrada HID (`nn::hid`)**: Onde injetamos analógicos e botões da Cereza e do Cheshire.
2. **Pipeline Gráfico Vulkan 1.3 / NVN**: Onde capturamos draw calls, pipelines de UI/HUD e geometria.
3. **Temporizador Monotônico (`nn::os::GetSystemTick`)**: Onde fornecemos os timestamps de sincronização.

Posicionando pontos de interceptação e watchpoints nessas fronteiras, rastreamos o fluxo diretamente para as structs e instâncias da engine da PlatinumGames.

```mermaid
flowchart TD
    subgraph Fronteiras["1. Fronteiras de Sistema (Sob Controle no Host)"]
        HID_L["Joy-Con Esquerdo (HID)\nAnalógico L + Botões L"]
        HID_R["Joy-Con Direito (HID)\nAnalógico R + Botões R"]
        VK["Vulkan 1.3 Draw Calls\nUI Atlas & Quads de HUD"]
        TIME["Timer Monotônico POSIX\nclock_gettime(CLOCK_MONOTONIC)"]
    end

    subgraph Rastreamento["2. Rastreamento e Watchpoints (De Fora para Dentro)"]
        WP_CEREZA["Watchpoint em Leitura de HID_L\nRastreia consumidor da Cereza"]
        WP_CHESHIRE["Watchpoint em Leitura de HID_R\nRastreia consumidor do Cheshire"]
        WP_UI["Interceptação de Vertex / Texture Hash\nLocaliza UIManager e Menus"]
        WP_TIME["Call Sites de GetSystemTick\nLocaliza TimeManager da Engine"]
    end

    subgraph Engine["3. Structs Internas da Engine PlatinumGames"]
        ENT_CEREZA["CerezaEntity / cPlayerCereza\nPosição, velocidade, feitiços"]
        ENT_CHESHIRE["CheshireEntity / cPlayerDemon\nFormas elementais, ataques"]
        CAM["CameraManager / cCameraGame\nOffsets de câmera isométrica"]
        TIMEMGR["TimeManager / g_SystemTime\nDelta time, sub-stepping"]
    end

    subgraph SDK["4. cereza_sdk (C++20: Headers .hpp + Fontes .cpp)"]
        SDK_CEREZA["cereza::player\nTelemetria, animação, binds"]
        SDK_CHESHIRE["cereza::cheshire\nModos elementais, IA/Follow"]
        SDK_CAM["cereza::camera\nZoom, campo de visão (FOV)"]
        SDK_TIME["cereza::time\nPasso de física dinâmico (60/120+ FPS)"]
        SDK_LOG["cereza::log\nLogs com níveis (DEBUG, INFO, WARN, ERROR)"]
    end

    HID_L --> WP_CEREZA --> ENT_CEREZA --> SDK_CEREZA
    HID_R --> WP_CHESHIRE --> ENT_CHESHIRE --> SDK_CHESHIRE
    VK --> WP_UI --> CAM --> SDK_CAM
    TIME --> WP_TIME --> TIMEMGR --> SDK_TIME
    SDK_CEREZA --> SDK_LOG
    SDK_CHESHIRE --> SDK_LOG
```

---

## 2. Princípio da Validação Empírica (Sem Regressão)

Toda informação descoberta pelo processo de engenharia reversa é submetida a três camadas de verificação empírica:
1. **Contrato de ABI em Tempo de Compilação (`static_assert`)**: Alinhamento e dimensões exatas de vetores, matrizes, quatérnions e structs de entidade.
2. **Testes Unitários e Invariantes Funcionais**: Executados via `tools/qa/sdk_test.sh` antes de qualquer integração, garantindo que as modificações fortalecem o ecossistema existente sem quebrar código prévio.
3. **Auditoria de Qualidade e Limites Modulares**: Integrada ao `tools/qa/audit.sh`, garantindo que os arquivos se mantenham organizados, legíveis (≤ 350 linhas ideal, teto de 450) e livres de artefatos proprietários. Desde 2026-11-29 a varredura cobre também `src/runtime/`, com allowlist para código gerado/vendored e baseline de dívida conhecida (aviso) que barra arquivos novos acima do teto (erro); ver `ROADMAP.md` §3.

---

## 3. As 5 Fases de Construção do `cereza_sdk`

### Fase 1: Catálogo de Endereços Base e Tabela de Símbolos (`symbols.toml`)
* Mapear o offset base virtual dos módulos (`main` em `0x7100000000`, `sdk` em `0x7500000000`).
* Criar ferramenta de extração de símbolos a partir de chamadas conhecidas do `nnSdk`.
* Estruturar o arquivo `symbols.toml` para armazenar nomes, offsets e descrições sem conter código proprietário.

### Fase 2: Rastreamento das Entidades da Cereza e do Cheshire
* Como o jogo adota mecânica bimanual, a separação de entrada no código da PlatinumGames é explícita:
  * O código da Cereza consome os buffers de entrada atribuídos ao controle esquerdo.
  * O código do Cheshire consome os buffers atribuídos ao controle direito.
* Mapear as structs de entidade em `cereza::player` e `cereza::cheshire` com implementações em `.cpp`.

### Fase 3: Rastreamento do TimeManager e Desacoplamento de FPS
* Localizar os call sites onde a engine lê o delta de tempo do frame.
* Isolar a variável que multiplica o avanço de animações e física.
* Criar uma interface limpa em `cereza::time` para permitir taxas de 60, 90, 120 ou 144+ FPS preservando a velocidade correta de simulação e das cutscenes.

### Fase 4: Otimização de Rotinas Críticas e Logging Estruturado
* Uma vez que funções matemáticas ou de colisão pesadas são identificadas no profiling:
  * Substituir rotinas emuladas lentas por implementações nativas com instruções SIMD modernas (AVX2 / SSE4.2 / NEON).
  * Canalizar telemetria via `cereza::log` com níveis para depuração precisa em tempo de execução.

### Fase 5: Validação e Testes Empíricos do SDK (`tools/qa/sdk_test.sh`)
* Executar continuamente a suíte de testes de sanidade para garantir:
  * Alinhamentos de structs (`alignof`, `sizeof`).
  * Integridade dos ponteiros de memória virtual (`GMemPtr`).
  * Preservação das deadzones de controle bimanual e cálculo trigonométrico da câmera isométrica.

### Fase 6: Estado de Jogo, Saves e Memória Viva (F0–F5 entregues; confirmação empírica pendente)
* Análise de viabilidade, evidências empíricas, matriz de funcionalidades e registro de implementação em
  [`docs/sdk_game_state_analysis.md`](sdk_game_state_analysis.md); espelho no `ROADMAP.md` (Fase 7).
* Entregue: build incremental por `-MMD`, leituras tipadas em `core/memory.hpp`, AOB genérico em
  `memory_scan.cpp`, **módulo de runtime** (`core/runtime.hpp` + `runtime.cpp`) com resolução/captura
  empírica de endereços, ponte C em `cereza_sdk_c.h` e enumeração de saves em `save_library.cpp`.
* **F3**: catálogo de 20 âncoras gerado por `extract_symbols.py` / `state_anchors.py` para
  `SDK/symbols.toml` (com xrefs e globais candidatos), paridade validada por `anchors_sync.py` no
  `audit.sh`, e `gameplay/world.hpp` + `world_state.cpp` lendo capítulo/ID/nome do mapa ao vivo de
  endereços capturados.
* **F4**: `tools/qa/state_probe.py` (snapshots `CZSP1` por `/proc/<pid>/mem` ou
  `cereza_sdk_probe_dump`, diff com heap limitado, ranking por dano/item/tempo/área, cruzamento dos
  7 candidatos e emissão de `runtime_capture`), `core/probe.hpp` + `state_probe.cpp`, 6 novos slots
  em `GameAddress` (19) e `gameplay/state.hpp` + `game_state.cpp` lendo vida, magia, stamina,
  condições, itens e horas (`HH:MM:SS`). `--selftest` integrado ao `audit.sh`.
* Validação: `runtime_capture`, `runtime_resolve`, `runtime_probe`, âncoras, chaves de mundo, estado de
  jogo, dump CZSP1 e saves sintéticos cobertos por `sdk_test.sh` com `static_assert`; integração
  SDK→Python verificada ponta a ponta; `audit.sh` permanece 100% verde.
* **F5**: página **"Infos"** em arquivo próprio (`launcher/ui/tabs/infos.py`) com a lógica de dados
  separada em `launcher/core/infos_data.py`; telemetria `key=value` produzida por
  `src/sdk/infos_export.cpp` via `cereza_sdk_infos_write` / `_tick` (chamado por `h_frame_clock`,
  opt-in por `CEREZA_INFOS_FILE`). A aba mostra estado vivo, saves, catálogo e origem, com `—`
  para campos ainda não capturados. `sdk_test_infos.cpp` e `infos_data.py --selftest` na suíte.
* Validação extra: `MainWindow` em Qt offscreen com a aba Infos registrada e renderizada;
  integração SDK → `logs/infos.txt` → página verificada ponta a ponta.
* **Execução empírica (2026-11-29)**: `tools/qa/state_confirm.py` rodou o jogo real como
  processo filho e tirou dois snapshots por `/proc/<pid>/mem`. Duas execuções **refutaram os 7
  candidatos estáticos** (inalterados; são ponteiros/tabelas) e motivaram a correção do
  heurístico de `damage` em `state_probe.py`. Registro em `docs/re_notes.md` §9.
* **Validação da telemetria no jogo real (2026-11-29)**: rebuild incremental de
  `libgame.so` com o SDK novo; execução real produziu `logs/infos.txt` (48 chaves), lido
  pela aba Infos em Qt offscreen. `runtime_ready_count=4` e
  `addr_model_lod_selector=710142c8d8` confirmaram o scanner AOB no binário real.
  A validação revelou que faltava o bootstrap do registry: `infos_tick()` agora chama
  `runtime_initialize()` uma única vez no primeiro quadro.
* **Detector de dano (2026-11-30)**: `tools/qa/state_damage.py` amostra a memória em
  rajada e detecta campos com forma de HP, com `--selftest` no `audit.sh`. A rota `fps`
  não tinha dano (0 candidatos); o usuário então gravou `build/routes/Demage` numa batalha.
* **Rota `Demage` + captura real**: 3 execuções de 100 amostras; `main+0x50c1eb4`
  (`2702→2584`, **0 subidas**, @44/@45) e `main+0x50c1f2c` (`463→438`) reproduziram
  exatamente em duas execuções independentes. `CEREZA_STATE_ADDRS="slot=0x..."` permite
  capturar sem recompilar e **sem versionar offsets** (sala limpa); validado no jogo real
  com `addr_cereza_health=71050c1eb4`, `runtime_ready_count=5` e vida em `logs/infos.txt`.
  Campos de vitalidade passaram a ser lidos como `u32`, com `0xFFFFFFFF` = não inicializado.
* **Confirmado (2026-11-30)**: o jogador deixou um inimigo bater na Cereza, paralisou outro
  com magia e **não atacou ninguém** — só a Cereza tomou dano e as pétalas caíram. Logo não
  há vida de inimigo nos dados: `main+0x50c1eb4` = `CEREZA_HEALTH`. A variável foi
  persistida no `extra_env` de `config/launcher.ini` (gitignorado): vida real em todo
  lançamento, nenhum offset versionado. `main+0x50bd4d4` é candidato a magia;
  `0x50c1f2c`/`0x50c20e8`/`0x50c0858` são medidores que regeneram.
* Pendente: confirmar `cereza_magic` / `cheshire_stamina` olhando o HUD numa rodada curta,
  e ligar `gameplay/*.cpp` (ainda maquetes sintéticas) à memória viva. Os demais campos da
  aba Infos mostram `—` até serem capturados via `CEREZA_STATE_ADDRS`.
