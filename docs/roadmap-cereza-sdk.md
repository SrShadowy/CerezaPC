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
3. **Auditoria de Qualidade e Limites Modulares**: Integrada ao `tools/qa/audit.sh`, garantindo que os arquivos se mantenham organizados, legíveis (≤ 350 linhas ideal) e livres de artefatos proprietários.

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
