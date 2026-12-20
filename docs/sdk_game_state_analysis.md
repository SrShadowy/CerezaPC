# Análise: SDK de Estado de Jogo e Memória (2026-11-29)

Objetivo pedido: ampliar o `cereza_sdk` com **vida, itens, fase, nome do mapa, condição da Cereza,
condição do Cheshire, quantidade de saves, horas totais do save** e uma camada de **memória do jogo**
mais completa. Originalmente uma análise de viabilidade e arquitetura; a seção 6 registra a
implementação de F0/F1/F2-parcial/F3/F4/F5 entregue em 2026-11-29.

> Protocolo de sala limpa: as observações abaixo foram feitas sobre artefatos **locais** do próprio
> usuário (`targets/exefs/*.elf`, `build/routes/*/userdata/save/*.dat`, `boot_trace.txt`). O documento
> registra somente metadados (nomes de strings, tamanhos, endereços virtuais relativos a `main`,
> hipóteses de layout). Nenhum byte de dump, save ou disassembly é reproduzido nem versionado.

---

## 1. Estado atual do SDK (inventário)

| Módulo | Lê memória real do jogo? | Observação |
|---|---|---|
| `core/memory.cpp` (208) | **sim** | `resolve_guest_range` + regiões + fallback `mincore` sobre o ponteiro guest |
| `core/time.cpp` (283) | **sim** | `FrameClock` mapeado em `offsets.hpp`, snapshot completo (`GuestTimeSnapshot`) |
| `graphics/model_lod.cpp` (93) | **sim** | assinatura AOB + varredura de `.text` + ponteiro do gerente |
| `gameplay/cereza.cpp` (34) | **não** | struct `CerezaEntity` com `health = 100.0f`; funções operam numa cópia local |
| `gameplay/cheshire.cpp` (44) | **não** | idem, `stamina = 100.0f` e modos sintéticos |
| `gameplay/camera.cpp`, `input.cpp`, `render.cpp` | **não** | álgebra/estado sintético |
| `storage/saves.cpp` (25) | **não** | monta o nome `SAVE:/SlotData_N` e valida uma struct local |

**Conclusão central:** o SDK já sabe **ler a memória viva** (é assim que o FPS destravado e o LOD
funcionam), mas a metade "gameplay/save" é uma **maquete**. Os `offsets.hpp` de gameplay/save
(`CEREZA_CONTROLLER_STR_OFFSET`, `CHESHIRE_BEHAVIOR_STR_OFFSET`, `SAVE_*`) estão declarados e
**nunca usados** — são âncoras órfãs, prontas para serem aproveitadas.

**Como a leitura funciona hoje:** `hostrt.c` mapeia a imagem do jogo em `0x7100000000`
(`plat_map_fixed(GUEST_BASE, IMAGE_SIZE)`). `resolve_guest_range` cai no ponteiro guest direto e
valida as páginas com `mincore`; por isso `read_guest_*` funciona em produção sem nenhuma chamada a
`set_guest_memory_base` (essa API é usada **apenas pelos testes**, via `map_guest_region`).

---

## 2. Evidências empíricas já disponíveis

### 2.1 Arquivos de save (do próprio runtime, em `userdata/save/`)

| Arquivo | Tamanho | Conteúdo observado |
|---|---|---|
| `GameData.dat` | 2304 B (`0x900`) | sem strings; cabeçalho + tabela de flags/potências de dois (unlocks globais) |
| `SlotData_N.dat` | 27440 B (`0x6B30`) | um arquivo por slot; existem localmente os slots `0` e `5` |

Achados no `SlotData`:

- **Offset `0x8DC`**: string ASCII terminada em NUL com o **nome da área/mapa salvo**
  (ex.: nomes de estágio; rota "ponte" e rota "fase1" diferem exatamente aqui). É o dado mais
  direto para "nome do mapa" **do save**.
- **Offset `0x66C0`**: segunda string ASCII (ex.: marcador de início). Candidato a nome de
  checkpoint/área de origem.
- **`0x900` e `0x920`**: dois blocos repetidos de floats (posições + `1.0f` + um float),
  compatíveis com posição de spawn da Cereza e do Cheshire.
- **Cabeçalho `0x00–0x20`**: campos `u32` pequenos que mudam entre rotas (candidatos a capítulo,
  fase, contadores). Um diff entre dois saves com progresso conhecido mapeia cada campo.
- `GameData.dat` não contém strings: **quantidade de saves** deve vir da enumeração de
  `SlotData_*.dat` no host, não de um campo "count".

O nome `SAVE:/SlotData_%d.dat` está em `main+0x19e4c4e` e `SAVE:/GameData.dat` em
`main+0x19bdedf` (confirmado pelo `boot_trace.txt`: `x2=0x71019bdedf` em `EnsureSaveData`).
Ambos já constam em `SDK/symbols.toml`.

### 2.2 Strings-âncora em `main.elf` (metadados; vaddr = offset de arquivo − `0x1000`)

| String | Vaddr em `main` | Uso provável |
|---|---|---|
| `CORE_CHAPTER_NAME_%02d` | `0x19cbbeb` | chave de localização do nome do capítulo |
| `CORE_CHAPTER_%02d` | `0x19e1a5e` | chave de capítulo (ID numérico) |
| `CORE_CHAPTER_100` | `0x19e4a06` | capítulo final/progressão |
| `CORE_MAP_NAME_%04d` | `0x19d1eb7` | chave de localização do nome do mapa |
| `CORE_MAP_NAME_%02d%02d` | `0x19eb3f6` | mapa composto (capítulo + área) |
| `CORE_MAP_RUB_%04d_%02d`, `CORE_CHAPTER_RUB_%02d_%02d` | `0x19ec...` | rubricas de mapa/capítulo |
| `CullingAreaName` / `cullingAreaName` | `0x19d66f2` / `0x19ec740` | nome da área de culling |
| `DisplayTime` | `0x19d9ccf` | candidato a campo de tempo exibido |
| `CerezaController_p213_Tutorial_Magic_Gauge_*` | `0x19c1b93` | medidor de magia |
| `BehaviorItem_Life`, `BehaviorItem_MagicPower` | `0x19c0244`, `0x19c1c08` | itens de vida / magia |
| `HUD_ITEMOBTAIN_TEXT_%03d`, `item_%04d`, `ItemSetType` | `0x19c26ac` etc. | inventário / obtenção de item |
| `CerezaController_p120/p140/p460_*`, `BehaviorBa*` | `0x19bc832` etc. | estados/condições da dupla |

**Não** aparecem strings óbvias `PlayTime`, `TotalPlayTime`, `HitPoint`, `PlayerHealth`.
Conclusão: **horas de jogo e HP são campos numéricos** dentro de struct/save, não valores com
nome legível — precisam ser localizados por diferença controlada, não por busca de string.

### 2.3 `boot_trace.txt`

- Thread `SaveDataExecuteThreadLoop` em `main+0x153f890` (já em `symbols.toml` como
  `worker_dispatch_fn`).
- Xrefs de `EnsureSaveData` / `MountSaveData` em `main+0x1541108` / `0x1541524`, com os ponteiros
  para as strings de save em `x2`. São os pontos de partida para achar o **layout em memória** do
  gerenciador de saves (e, a partir dele, o play time ao vivo).

---

## 3. Matriz de viabilidade por funcionalidade

| Pedido | Fonte de dados | Viabilidade | O que falta |
|---|---|---|---|
| **Quantidade de saves** | enumeração de `SlotData_*.dat` no host | 🟢 **agora** | nenhum offset novo |
| **Nome do mapa (do save)** | string `0x8DC` do `SlotData` | 🟢 **agora** | validar tamanho/encoding do campo |
| **Fase / capítulo (do save)** | `u32` no cabeçalho do `SlotData` | 🟡 **curto** | 1 diff entre 2 saves com capítulo conhecido |
| **Horas totais do save** | campo numérico no `SlotData`/`GameData` | 🟡 **curto** | 2 saves com intervalo de tempo conhecido → diff |
| **Vida / itens / condições (do save)** | campos no `SlotData` | 🟡 **médio** | mesma técnica de diff, vários campos |
| **Memória do jogo (API genérica)** | `core/memory.cpp` | 🟢 **agora** | sobrecargas tipadas, ponteiros, cstring, AOB reutilizável |
| **Fase / nome do mapa (ao vivo)** | xrefs de `CORE_CHAPTER_*` / `CORE_MAP_NAME_*` → IDs em guest | 🟡 **médio** | rastrear xrefs e achar os inteiros de estado |
| **Vida / itens / condições (ao vivo)** | structs de entidade na memória guest | 🔴 **RE nova** | watchpoints + diff de snapshots; nenhum offset hoje |

A distinção importante: **"do save"** (parser de arquivo, roda fora do jogo, trivial de testar)
vs. **"ao vivo"** (precisa de engenharia reversa nova na memória guest).

---

## 4. Arquitetura proposta (respeitando o `AGENTS.md`)

### 4.1 Novos/módulos estendidos

| Arquivo | Teto | Conteúdo |
|---|---|---|
| `SDK/core/memory.hpp` (21 → ≤ 120) | 120 | sobrecargas `read_guest_u8/u16/i32/f32`, `read_guest_ptr`, `read_guest_cstring`, `read_guest_array`; **sem templates** no header público |
| `SDK/gameplay/state.hpp` (novo) | 120 | POD `GameStateSnapshot`, `CerezaCondition`, `CheshireCondition`, `ItemEntry`, `EntityVitals` |
| `SDK/gameplay/world.hpp` (novo) | 120 | POD `WorldSnapshot` (capítulo, fase, ID/nome do mapa), `AreaId` |
| `SDK/storage/saves.hpp` (24 → ≤ 120) | 120 | `SaveSlotSummary`, `SaveLibrarySnapshot` (nº de slots, soma de horas), assinaturas de enumeração/leitura |
| `src/sdk/game_state.cpp` (novo) | 300 | leitura viva de HP/magia/itens/condições por cadeia de ponteiros |
| `src/sdk/world_state.cpp` (novo) | 300 | capítulo/mapa ao vivo |
| `src/sdk/save_library.cpp` (novo) | 300 | scan POSIX de `userdata/save/`, parse dos `.dat`, soma de play time |
| `src/sdk/memory_scan.cpp` (novo) | 300 | AOB genérico (hoje duplicado em `model_lod.cpp`), mantendo `memory.cpp` ≤ 300 |
| `src/sdk/offsets.hpp` (76 → ≤ 120) | 120 | offsets novos **por domínio**, comentados com a origem empírica |
| `SDK/cereza_sdk_c.h` (41 → ≤ 120) + `src/sdk/c_api.cpp` (58 → ≤ 300) | — | entry points C para hooks/menu F1/launcher consumirem a telemetria |
| `tools/qa/sdk_test_state.cpp`, `sdk_test_saves.cpp` (novos) | — | memória sintética via `map_guest_region` + `static_assert` de tamanhos |

Todos os offsets, assinaturas AOB e detalhes de guest ficam **exclusivamente** em `src/sdk/`.
Headers públicos continuam só com POD, enumerações e assinaturas.

### 4.2 Pré-requisitos (dívidas que esta frente expõe)

1. **Compilação incremental quebrada.** `tools/build/build_sdk.sh` recompila **todas** as 12
   unidades quando `offsets.hpp` ou `guest_internal.hpp` muda (o `if` testa esses dois arquivos
   para todo `.cpp`). A Regra 3 exige que alterar um offset recompile **só** a unidade do SDK.
   Antes de adicionar ~10 offsets, fatiar `offsets.hpp` por domínio (`offsets_time.hpp`,
   `offsets_world.hpp`, `offsets_save.hpp`, `offsets_entities.hpp`) ou usar dependências `-MMD`.
2. **Dois arquivos de build.** Todo `.cpp` novo precisa entrar em `SOURCES` do `build_sdk.sh`
   **e** em `SDK_SOURCES` do `SDK/CMakeLists.txt`.
3. **Regiões sem proteção.** `g_regions`/`g_region_count` em `memory.cpp` são globais não atômicos,
   com 16 slots fixos. A descoberta de estado ao vivo deve preferir o fallback direto (imagem já
   mapeada) e evitar registrar regiões por frame; se precisar, proteger com mutex/atômicos.
4. **`offsets` órfãos.** `CEREZA_CONTROLLER_STR_OFFSET`, `CHESHIRE_BEHAVIOR_STR_OFFSET` e os
   `SAVE_*` devem ser ou usados ou removidos, com a descoberta registrada em `symbols.toml`
   (via `tools/qa/extract_symbols.py`, nunca edição manual) e em `docs/re_notes.md`.
5. **Headers gerados commitados** (ver `ROADMAP.md` §3, "Sala limpa"): novos offsets não devem
   repetir esse erro.

### 4.3 Metodologia de descoberta empírica (sem quebrar a sala limpa)

Para os campos 🔴/🟡 (HP, itens, condições, play time):

1. Instrumento **somente no alvo de QA**: um snapshot numérico da memória guest via C API do SDK,
   gravado em `${TMPDIR:-/tmp}/cereza_qa` (nunca no git), sem disassembly e sem bytes de dump.
2. Dois snapshots com **uma única mudança conhecida**: levar dano (HP cai), pegar um item
   (contador sobe), trocar de área (ID do mapa muda), avançar ~1 minuto (play time sobe).
3. Diff dos snapshots → offsets candidatos; confirmar com um terceiro snapshot e com uma rota
   gravada (`tools/qa/route.sh`), que já é determinística.
4. Codificar o offset validado como `constexpr` em `src/sdk/offsets.hpp`, com `static_assert` do
   tamanho/alinhamento e um teste sintético em `sdk_test.sh` (padrão já usado em
   `sdk_test_time.cpp` / `sdk_test_graphics.cpp`).
5. Repetir para cada campo; **nenhum** byte de save/dump é versionado — só metadados.

### 4.4 Onde a telemetria aparece para o usuário

- **Menu F1 / launcher**: via `SDK/cereza_sdk_c.h` → hooks C → `logs/game.log` (o launcher já lê
  esse log em `launcher/ui/tabs/game_log.py`). Alternativa: um `WT_STATE_DUMP` opcional.
- **Suíte QA**: `sdk_test.sh` + `audit.sh` permanecem 100% verdes; todo novo `.cpp` entra no
  orçamento e todo novo offset ganha teste.

---

## 5. Fases de execução sugeridas

| Fase | Entrega | Risco |
|---|---|---|
| **F0** | Corrigir `build_sdk.sh` (incremental) + fatiar `offsets.hpp` | baixo, pré-requisito |
| **F1** | `SDK/core/memory.hpp` ampliado + `memory_scan.cpp` (AOB reutilizável) + testes | baixo |
| **F2** | `save_library.cpp`: nº de saves, nome do mapa salvo, capítulo/fase, horas (com diff empírico) | baixo/médio |
| **F3** | `world_state.cpp`: capítulo/mapa **ao vivo** via xrefs das chaves `CORE_*` | médio |
| **F4** | `state.hpp` + `game_state.cpp`: vida, magia, itens, condições ao vivo | alto (RE nova) |
| **F5** | C API + menu F1/launcher + `docs/`, `ROADMAP.md`, `SHADOW_CHANGES.md` | baixo |

> **Status em 2026-11-29**: as seis frentes foram entregues e validadas (seção 6), incluindo
> duas execuções reais do jogo e a validação da telemetria. A tabela acima é o plano original,
> mantida como histórico. A única pendência é a **confirmação semântica** por dano determinístico.

---

## 6. Implementação entregue em 2026-11-29 (F0 + F1 + F2 parcial + F3 + F4 + F5)

| Frente | Entrega |
|---|---|
| **F0** | `tools/build/build_sdk.sh` agora usa dependências `-MMD` por objeto. `offsets.hpp` ficou só com as 3 constantes de layout compartilhadas; `offsets_time.hpp` isola o `FrameClock`, `model_lod.cpp` guarda seus próprios offsets e 5 `.cpp` sintéticos deixaram de incluir `offsets.hpp`. Medido: tocar `offsets_time.hpp` recompila **1** unidade; `game_anchors.hpp` → **1**; `SDK/core/runtime.hpp` → **2**. |
| **F1** | `SDK/core/memory.hpp`: leituras `u8/u16/i32/f64`, `read_guest_ptr`, `read_guest_bytes`, `read_guest_cstring` e escritas `u32/u64`. `memory_scan.cpp` extrai o AOB genérico que antes vivia dentro de `model_lod.cpp` (`find_signature_in_text`), sem mudar a API pública do LOD. |
| **Runtime (novo módulo)** | `SDK/core/runtime.hpp` + `src/sdk/runtime.cpp`: `GameAddress` (12 slots), `AddressSource` (`STATIC_LAYOUT` / `SIGNATURE` / `POINTER_CHAIN` / `CAPTURED`), `GameAnchor` (15 âncoras), `GameSignature`. API: `runtime_initialize`, `runtime_resolve`, `runtime_query`, `runtime_is_ready`, **`runtime_capture`** (registra um endereço descoberto com o jogo aberto), `runtime_read_pointer`, `runtime_probe`, `runtime_anchor`, `runtime_find_signature`, `runtime_reset`. Estado em `std::atomic`, zero alocação no frame, offsets só em `src/sdk/`. |
| **Exportação C** | `SDK/cereza_sdk_c.h` + `src/sdk/c_api.cpp`: 12 novos entry points `cereza_sdk_runtime_*` e `cereza_sdk_save_*` para hooks, menu F1 e launcher. |
| **F2 parcial** | `SDK/storage/saves.hpp` + `src/sdk/save_library.cpp`: `storage_count_slots`, `storage_read_slot_summary` (nome da área em `0x8DC`), `storage_read_library`. Horas/capítulo ficam em `0` até o campo ser descoberto — `// shortcut:` documentado, a ser ligado a `runtime_capture(GameAddress::PLAY_TIME, ...)`. |
| **QA** | `sdk_test_runtime.cpp` (captura, resolução, âncoras, AOB, ponte C, `static_assert` de POD) e `sdk_test_saves.cpp` (saves sintéticos em diretório temporário, sem depender de dados reais). `sdk_test.sh` 100%, `audit.sh` 0 erros. |

### F3 (2026-11-29): catálogo de âncoras e mundo ao vivo

- **`tools/qa/extract_symbols.py` + `tools/qa/state_anchors.py`**: as 20 âncoras passaram a ser geradas a
  partir do `main.elf` local e escritas em `SDK/symbols.toml` (`[sdk.state_anchors]`). O gerador faz
  **um único passe** sobre o `.text` (≈1 s) e reutiliza o mapa de xrefs para as buscas antigas e novas;
  a saída é determinística e preservou todos os valores pré-existentes do catálogo.
- **Xrefs levantados** (`[sdk.state_anchors.xrefs]`): `CORE_CHAPTER_NAME_%02d` → 2 call sites,
  `CORE_CHAPTER_%02d` → 2, `CORE_MAP_NAME_%04d` → 3, `CORE_MAP_NAME_%02d%02d` → 6.
  `[sdk.state_anchors.candidates]` lista 7 globais próximos (ex.: `0x5039eb0`, `0x5079734`) —
  **candidatos**, não offsets confirmados; são o ponto de partida para watchpoints com o jogo aberto (F4).
- **Paridade anti-regressão**: `tools/qa/anchors_sync.py` compara `symbols.toml` com
  `src/sdk/game_anchors.hpp` e é executado pelo `audit.sh` (etapa 7/8). Medido: alterar 1 offset no header
  → `exit=1` com a divergência apontada.
- **API de mundo ao vivo**: `SDK/gameplay/world.hpp` + `src/sdk/world_state.cpp` — `WorldSnapshot`
  (capítulo, ID do mapa, chaves `CORE_CHAPTER_%02d` / `CORE_MAP_NAME_%04d`, nome lido da guest),
  `format_chapter_key`, `format_map_key` e `read_world_state`. Cada campo vem de um endereço
  **capturado isoladamente** (`GameAddress::WORLD_STATE`, `MAP_ID`, `MAP_NAME`); nenhum layout de struct
  da engine é inventado. Ponte C: `CerezaWorldSnapshot`, `cereza_sdk_world_read`,
  `cereza_sdk_world_map_key`, `cereza_sdk_world_chapter_key` (com `static_assert` de ABI).
- **QA**: `sdk_test_world.cpp` com memória guest sintética, `static_assert` de POD/ABI e testes das
  chaves; `sdk_test.sh` 100%, `audit.sh` 0 erros.

> O texto **localizado** do nome do mapa/capítulo continua vindo das tabelas de mensagem do RomFS;
> o SDK expõe o ID, a chave de localização e a string que a engine mantém na memória.

### F4 (2026-11-29): descoberta empírica e estado de jogo

- **`tools/qa/state_probe.py`** (297 linhas): lê a memória guest do processo em execução via
  `/proc/<pid>/mem` (Linux First) ou consome um dump do SDK; tira snapshots **numéricos** no formato
  `CZSP1` (magic + registros `u64 LE do endereço` + 4096 bytes por página legível). `diff` compara
  dois momentos com heap limitado (varre 51 MiB sem acumular milhões de resultados) e ranqueia por
  critério (`damage`, `item`, `time`, `area`, `all`), interpretando cada palavra como `u32` **e** `f32`.
  `candidates` cruza os 7 globais estáticos de `symbols.toml`; `--emit-capture` imprime linhas
  `runtime_capture(GameAddress::…, 0x…)` prontas para alimentar o SDK. `--selftest` roda no `audit.sh`.
- **Caminho alternativo no SDK**: `SDK/core/probe.hpp` + `src/sdk/state_probe.cpp` —
  `probe_dump_region(path, vaddr, size)` com buffer estático de 4 KiB (zero alocação no frame),
  exportado em C como `cereza_sdk_probe_dump`. Útil quando `ptrace_scope` bloqueia `/proc/<pid>/mem`.
- **Slots nomeados**: `GameAddress` ganhou `CEREZA_HEALTH`, `CEREZA_MAGIC`, `CEREZA_CONDITION`,
  `CHESHIRE_STAMINA`, `CHESHIRE_CONDITION`, `ITEM_COUNT` (19 slots no total). Cada um é **um escalar
  isolado** — nenhum layout de struct da engine é presumido.
- **Consumidor**: `SDK/gameplay/state.hpp` + `src/sdk/game_state.cpp` — `GameStateSnapshot`
  (vida, magia, stamina, condições, itens, segundos de jogo), `format_play_time` (`HH:MM:SS`) e
  `read_game_state()` lendo os endereços capturados, com um flag `valid` por campo. Ponte C:
  `CerezaGameStateSnapshot` + 2 entry points, com `static_assert` de ABI.
- **Integração verificada sem o jogo**: um dump gerado por `probe_dump_region` sobre memória
  sintética foi lido por `state_probe.py`; `candidates` apontou `main+0x5039eb0` mudando `100 → 87`,
  `diff --kind damage` ranqueou `0x7105039eb0` e `--emit-capture` emitiu a linha de captura.
- **Runbook** (com o jogo aberto, `--pid` opcional):
  ```bash
  python3 tools/qa/state_probe.py snapshot --out ${TMPDIR:-/tmp}/cereza_qa/before.bin \
      --range 0x1d66810 0x338f7f0          # .bss de main
  # levar dano / pegar item / trocar de area / esperar ~1 min
  python3 tools/qa/state_probe.py snapshot --out ${TMPDIR:-/tmp}/cereza_qa/after.bin \
      --range 0x1d66810 0x338f7f0
  python3 tools/qa/state_probe.py candidates ${TMPDIR:-/tmp}/cereza_qa/before.bin ${TMPDIR:-/tmp}/cereza_qa/after.bin
  python3 tools/qa/state_probe.py diff ${TMPDIR:-/tmp}/cereza_qa/before.bin ${TMPDIR:-/tmp}/cereza_qa/after.bin \
      --kind damage --top 20 --emit-capture CEREZA_HEALTH
  ```
  Snapshots ficam em `${TMPDIR:-/tmp}/cereza_qa` (fora do git); nenhum byte de dump/save é versionado.

> **`+1` é ambíguo**: um contador de tempo e um contador de item aparecem juntos no critério `item`.
> A ferramenta ranqueia; a decisão semântica (qual endereço é vida, qual é item) é do operador,
> confirmada com uma terceira amostra antes de virar `constexpr`.

### F5 (2026-11-29): página "Infos" à parte

- **`launcher/ui/tabs/infos.py` (arquivo próprio)**: nova aba do livro, ao lado de "Game Chronicle",
  somente leitura, atualizada a cada 1 s por `QTimer`. A lógica de dados fica **separada** em
  `launcher/core/infos_data.py` (stdlib puro, sem PyQt6, com `--selftest` no `audit.sh`).
- **Produtor de telemetria**: `src/sdk/infos_export.cpp` + `src/sdk/infos_export.hpp` —
  `cereza_sdk_infos_write(path)` serializa `key=value` com `read_game_state()`, `read_world_state()`,
  `storage_read_library()`, `runtime_ready_count()` e os 19 endereços de `GameAddress`;
  `cereza_sdk_infos_tick()` é chamado por `h_frame_clock` e agenda a escrita a cada
  `WT_INFOS_EVERY_MS` **milissegundos** (padrão 10000; `WT_INFOS_EVERY` é alias). A cadência é por
  tempo, não por quadros — o antigo `600` quadros valia ~10 s a 60 fps mas só 4,2 s a 144 fps.
  A escrita roda numa thread de telemetria (tmp + rename atômico), então não há `fopen`/`fsync`
  na thread do jogo. É **opt-in**: sem `CEREZA_INFOS_FILE` (definido por `launcher/core/runner.py`
  como `logs/infos.txt`) o tick não faz nenhuma I/O. `getenv` lido uma única vez (Regra 5.4).
- **Seções da página**: *Live state* (vida, magia, stamina, condições, itens, horas, capítulo, mapa),
  *Saves* (slots + nomes de área de `SlotData_*.dat`), *Runtime and discovery* (endereços resolvidos,
  âncoras/xrefs/candidatos de `symbols.toml`) e *Source* (processo, arquivo, último update).
  Campos sem endereço capturado ou com o jogo fechado mostram `—`: a UI **nunca inventa valores**.
- **Integração verificada**: `MainWindow` construída em Qt offscreen com a aba Infos registrada e
  renderizada; um arquivo escrito pelo SDK (`cereza_sdk_infos_write`) foi lido por `infos_data.py`
  e renderizado com `87.500000` de vida, `12` itens, `12:34:56` de horas, capítulo `7` e mapa `TO_FOREST`.
- **QA**: `sdk_test_infos.cpp` (conteúdo do arquivo, campos válidos/inválidos, `tick`) e
  `infos_data.py --selftest` (telemetria, saves sintéticos, seções, catálogo) integrados a
  `sdk_test.sh` e `audit.sh`. Traduções adicionadas a `en.json` / `pt_BR.json`.

### Execução empírica com o jogo aberto (2026-11-29)

- **`tools/qa/state_confirm.py` (novo)**: lança `build/cereza-game` como **processo filho**
  (`ptrace_scope=1` só permite ao pai ler `/proc/<pid>/mem`), espera `WT_FRAMELOG=60` atingir
  20 marcas (~1200 quadros, dentro do gameplay) e tira dois snapshots de 240 páginas
  (983.040 bytes) em `main+0x5000000..0x50F0000`. O save real nunca é escrito: `WT_USERDATA`
  aponta para uma cópia em `${TMPDIR:-/tmp}/cereza_qa`.
- **Resultado de duas execuções independentes** (rota `fps`, frame-marks 20→48 e 21→33):
  os **7 candidatos estáticos estão todos inalterados** — são ponteiros/tabelas
  (`0x1D50000`, `0x1D5F000`, `0xFFFFFFFF`), não campos de estado. Foram **refutados** e o
  catálogo `symbols.toml` agora os marca como tal (`docs/re_notes.md` §9).
- **Correção orientada por evidência**: ponteiros como `main+0x50cd1b0`
  (`896856144 → 896856112`) entravam no critério `damage` porque sua leitura `f32` é um
  denormal que "cai". `state_probe.py` passou a exigir `f32 >= 1.0` no ramo float e
  `u32 <= 1e6` em `item`/`time`; `--selftest` cobre o caso. O ranking real ficou limpo.
- **Endereços que mudaram de fato** (semântica **não** confirmada) estão listados em
  `docs/re_notes.md` §9: contadores decrescentes pequenos, contadores `+1` e pares de floats
  (provavelmente câmera/posição). Nenhum é HP ou item sem uma mudança controlada.
- **Conclusão honesta**: a infraestrutura F0–F5 funciona de ponta a ponta com o jogo real,
  mas **nenhum endereço de entidade foi confirmado**. A página Infos continua mostrando `—`
  em vida/itens/condições, como desenhado. Falta uma rota com dano determinístico.

### Validação da telemetria no jogo real (2026-11-29)

- **Build**: `tools/build/build_game.py` em modo incremental — 1 unidade recompilada
  (`hooks_timing.c`), `libgame.so` (176 MB) e `cereza-game` relinkados com o `libcereza_sdk.a` novo.
- **Execução**: jogo real como processo filho, `WT_SHOW=0`, rota `fps`,
  `CEREZA_INFOS_FILE=logs/infos.txt` (o mesmo caminho que `runner.py` define),
  `WT_INFOS_EVERY_MS=2000` (~2 s), `WT_USERDATA` em cópia temporária.
- **Resultado**: `logs/infos.txt` com 48 chaves foi produzido pelo próprio jogo, lido por
  `infos_data.py` e renderizado pela aba Infos em `MainWindow` offscreen.
  `runtime_ready_count=4`, `addr_time_manager=7101db5750`,
  `addr_clock_override=7101d5bbd8`, `addr_tick_frequency=71050ccae8` e
  **`addr_model_lod_selector=710142c8d8`** — a assinatura AOB do `MODEL_LOD_SELECTOR_SIG`
  foi encontrada no binário real, confirmando o scanner de F1 em produção.
- **Bug encontrado e corrigido**: na primeira execução todos os `addr_*` saíam `0`, porque
  nada chamava `runtime_initialize()` dentro do jogo. `infos_tick()` passou a fazer um
  **bootstrap único** (`std::atomic<bool>::exchange`) no primeiro quadro; `sdk_test_infos.cpp`
  agora asserta que `addr_time_manager` deixa de ser zero após o tick.
- **`state_confirm.py`** passou a definir `CEREZA_INFOS_FILE` / `WT_INFOS_EVERY_MS` e a imprimir
  o resumo da telemetria, tornando a validação reproduzível com um único comando.
- `logs/infos.txt` é ignorado pelo git (`.gitignore:80`) — a telemetria não é versionada.

### Detector de dano (`tools/qa/state_damage.py`, 2026-11-30)

Não existe hook/cheat de dano no runtime e gravar uma rota nova exige alguém jogando.
Em vez de esperar por isso, a confirmação foi transformada em **detecção automática de forma**:

- O jogo roda como processo filho e a memória guest é amostrada em **rajada**
  (`--samples N --interval S`) sobre a janela `main+0x5000000..0x50F0000`.
- Para cada palavra que muda, monta-se a série temporal (`u32` e `f32`). Um campo com
  forma de HP tem **platô → queda discreta → platô**. São descartados: timers (só sobem),
  posições (mudam em toda amostra), ponteiros (u32 grande / f32 denormal), flags 0/1,
  estáticos e **contadores de quadro** (quedas de exatamente 1 em valores 1–11).
- `--selftest` (no `audit.sh`) cobre vida `u32`/`f32` e todos os descartes com séries sintéticas.
- **Execução real** (rota `fps`, 14 amostras a 1 s): 10 candidatos apareceram — todos
  contadores regressivos em **pares idênticos** (`0x50cd1f4`/`0x50cd1ac` = `11→10→9`,
  `0x50cce14`/`0x50ccdcc` = `4→3→2`), típicos de contagem de quadro/animação, não vida.
  O filtro foi endurecido (`--min-value 20`, `--min-drop 2`); a re-análise offline e uma
  nova execução de 8 amostras deram **0 candidatos**. Conclusão honesta: **a rota `fps`
  não provoca dano**, e o detector não apresenta falsos positivos.
- **Modo interativo** — é o passo que resta, e não depende de gravar rota:

  ```bash
  python3 tools/qa/state_damage.py --interactive --samples 40 --interval 0.5
  # o jogo abre com janela (sem WT_PLAY); jogue, leve dano e aguarde o relatório
  ```

  O endereço ranqueado pode então ser passado a
  `runtime_capture(GameAddress::CEREZA_HEALTH, ...)`. `--emit-capture` já imprime as linhas.
- Séries e snapshots ficam em `${TMPDIR:-/tmp}/cereza_qa/cereza_damage` (fora do git).

### Rota de dano gravada e captura configurável (2026-11-30)

- **Rota**: `build/routes/Demage/input.rec` (790 eventos, âncoras 0–4/6, ~3500 polls),
  gravada pelo usuário numa batalha (screenshot: Cereza, Cheshire e o inimigo vermelho no
  círculo de invocação). `state_damage.py --route Demage --samples 100 --interval 0.5
  --wait-frames 2 --min-value 1 --min-drop 1` foi executado **3×**; as duas últimas
  execuções foram comparadas amostra a amostra via `history/run_*.json`.
- **Campos reproduzíveis** (2 execuções independentes, mesma rota, mesmo save):

  | Endereço | run2 | run3 | 1ª mudança | Quedas | Subidas |
  |---|---|---|---|---|---|
  | `main+0x50c1eb4` | `2702→2584` | `2702→2584` | @44 / @45 | 118 / 118 | **0 / 0** |
  | `main+0x50c1f2c` | `463→438` | `463→438` | @44 / @45 | 26 / 26 | 1 / 1 |
  | `main+0x50bd4d4` | `1166→784` | `1168→784` | @0 | 382 / 384 | 0 / 0 |
  | `main+0x50c20e8` | `3500→3473` | `3500→3473` | @58 | — | — |
  | `main+0x50c0858` | `3500→3449` | `3500→3449` | @48 | — | — |

  A amostra 46 reúne **23 campos** mudando juntos e a 58 reúne **68** — assinatura dos
  eventos de combate. Os contadores `0x50cba94`/`0x50cba98` (já vistos antes) mudam desde
  a amostra 0 e foram corretamente descartados.
- **Semântica confirmada pelo jogador**: ele chega ao local de batalha, **deixa um inimigo
  bater na Cereza**, depois paralisa outro com magia, **sem chamar o Cheshire para atacar e
  sem bater em ninguém** — apenas a Cereza toma dano. As **pétalas brancas** (vida da Cereza)
  caíram. Consequência decisiva: **não há vida de inimigo nos dados**; todos os campos que
  caem pertencem à Cereza. `main+0x50c1eb4` foi dado como `CEREZA_HEALTH` (**REFUTADO em 2026-11-30, ver "Revisão" abaixo**), com a
  série do golpe: −12 @45, −5 @48, −17 @50, −2 @51, **−80 @52**, −2 @90, zero subidas.
- **Interpretação refinada dos demais campos** (todos da Cereza, sem dano a inimigos):
  `main+0x50bd4d4` (`1168→784`: −218 @49, −80 @50, −68 @51, sem subidas) é o candidato
  mais forte a **magia/mana consumida na paralisação** — queda grande e rápida, concentrada
  em ~1 s. `main+0x50c1f2c` (`463→438`, **+1 @54**) e `main+0x50c20e8` / `0x50c0858`
  (`3500`, com várias subidas) são **medidores que regeneram** (stamina/recurso), não vida.
  Permanecem como candidatos documentados, **não** mapeados a slots: falta uma rodada
  olhando o HUD de magia para cravar `cereza_magic` / `cheshire_stamina`.
- **Persistência local**: `CEREZA_STATE_ADDRS=cereza_health=0x71050c1eb4` foi gravado no
  `extra_env` de `config/launcher.ini` (ignorado pelo git, `.gitignore:64`), preservando
  `mangohud`, `language=pt_BR` e as demais opções. `build_launch()` injeta a variável no
  processo do jogo — a aba Infos mostra a vida real em todo lançamento, sem digitar de novo.
- **Captura sem recompilar, sem versionar offsets**: `CEREZA_STATE_ADDRS="cereza_health=0x...;
  item_count=0x..."` é lido uma vez em `runtime_initialize()`; nomes desconhecidos geram aviso.
  Os endereços ficam na máquina do usuário (variável de ambiente / aba Preparações do launcher),
  nunca no git — atendendo ao protocolo de sala limpa.
- **Correções orientadas pelos dados**: os campos de vitalidade são **u32**, não `f32`
  (`game_state.cpp` converte para o `f32` do snapshot); `0xFFFFFFFF` é o sentinela de
  "campo não inicializado" no boot e agora resulta em `valid=false` (`—` na UI) em vez de
  `4294967296`. `--emit-capture`/`--emit-env` imprimem a linha pronta.
- **Validação real**: `libgame.so` relinkado; jogo executado com
  `CEREZA_STATE_ADDRS=cereza_health=0x71050c1eb4` produziu `logs/infos.txt` com
  `addr_cereza_health=71050c1eb4`, `runtime_ready_count=5`, `saves_slot_count=3` e um valor
  real de vida (`4095` no início da rota; `2702→2584` durante a batalha nas amostragens).

### Revisão da confirmação de `CEREZA_HEALTH` (2026-11-30): REFUTADA

**A confirmação anterior foi um falso positivo.** Com `--wait-frames 2` a amostragem (100 × 0,5 s) cobre os quadros
~120–1300 da rota `Demage`: capturas (`CEREZA_SHOT_EVERY`) mostram **logo, título e menu de carga** nesse trecho. O
combate real só acontece depois (a pétala do HUD pisca em vermelho perto dos quadros **3645** e **4095–4185**). Os campos
`main+0x50c1eb4`, `0x50c1f2c`, `0x50c0858`, `0x50c20e8` e `0x50bd4d4` mudavam durante o menu (efeitos/pools), não por dano.

Teste de controle (`--wait-frames 58 --interval 0.4`, quadros 3480–4440, que contêm os dois golpes): **nenhum desses
campos muda**; `0x50bd4d4` só mexe nas 2 primeiras amostras e os demais nem aparecem. Nenhum campo `u32` com forma de HP
muda junto com os golpes (só 4 contadores minúsculos). Reforços: valor `4095` no início vs `2702` já no menu, e a única
escrita direta (`f_71014a1590`, `c_01b8.c:2760`) grava `contagem-1` de uma tabela de registros de 0x48 bytes.

**Status na época: não mapeado (resolvido na seção "Resolução" abaixo).** Não usar `CEREZA_STATE_ADDRS=cereza_health=0x71050c1eb4`. Próximos passos:
ampliar a janela (`--scan-off/--scan-size`, o campo pode estar fora de `main+0x5000000..0x50F0000`, ex.: heap/entidade
via ponteiro), tentar `f32` e pétalas como contagem pequena (`--min-value 1` já cobre), e sempre posicionar a amostragem
com `--wait-frames` (`WT_FRAMELOG=60`: N marcas = quadro 60·N) conferindo por captura que o trecho contém o combate.

**Busca ampla (2026-11-30, SIGSTOP em quadros fixos da rota `Demage`: 3570, 3720, 3900, 4050, 4260).** Varridas as regiões
rw do guest: dados do `main` (`0x7101bd8000..0x71050f6000`), heap (`0x7120000000..0x71e8200000`) e `0x7500000000`
(~1,2 GB não-zero). Critério: muda no 1º golpe (3645), fica estável entre os golpes e cai no 2º (4095–4185). Resultado:
433 mil palavras mudam no 1º golpe; **277 `u32` e 2494 `f32`** passam no filtro de forma, e nenhum se destaca: os `u32` são
contadores de referência / índices de pool (ex.: `0x7122f29984` = 642→641→628, vizinho de ponteiros e de índices 643, 651…) e os
`f32` são posições/animação (centenas por página). **A vida não foi identificada.** Para decidir é preciso uma segunda fonte
de verdade (ex.: uma rota só com o 2º golpe, ou localizar a entidade da Cereza pela posição e ler a vida no mesmo struct).

### Resolução: `CEREZA_HEALTH` = `main+0x2edbe80` (2026-11-30, confirmado por escrita)

Com a rota nova `DanoSo` (só golpes, sem magia) e marcos fixos (quadros 3540, 3780, 3960, 4140, 4560, 4800), quatro cópias
`u32` caem **exatamente 2 por dano**: `8→6→4→2` (na `Demage`: `10→8→6`): `main+0x2edbe80`, `main+0x5044ff8`,
`main+0x5045014` e `main+0x5078e68` (mais `main+0x5045000` = valor+2, `0xFFFFFFFF` antes de inicializar). Unidade: **meias-pétalas**
(`raw/2` = pétalas; 10 = 5 pétalas).

**Teste causal** (rota `DanoSo`, jogo pausado com `SIGSTOP` no quadro 3300, escrita via `/proc/pid/mem`): valor forçado a `2`,
o golpe seguinte (~quadro 3690) **derruba a Cereza** (tela de derrota no 3900; a rota normal segue no combate). Escrita em
**uma cópia por vez**: só `main+0x2edbe80` derruba a Cereza e **mantém** o valor escrito; as outras três são **sobrescritas de
volta para 8** em ~1 s (cópias derivadas, de leitura). **A fonte é `main+0x2edbe80`.**

Uso: `CEREZA_STATE_ADDRS=cereza_health=0x7102edbe80` (u32; `game_state.cpp` converte para o `f32` do snapshot). O valor bruto está
em meias-pétalas. O offset continua fora do código versionado (variável de ambiente / `launcher.ini` local). Ainda sem medir:
o máximo (10 observado), cura e o `cereza_magic` (os campos `0x50bd4d4…` anteriores seguem refutados).

### Estrutura da vida e demais campos (2026-11-30)

`main+0x2edbe80` (vida) é o início de uma estrutura de **estado de save em memória** (dados do `main`): `+0x80` vida (10 = cheia),
`+0x8d` string da área do **último save** (`r147_SAVE02`), `+0x140..0x148` três floats estáveis (~228, ~697), `+0x170 = 100`
(constante) e `+0x17c` (serra 0..~127, +0,64/quadro: **contador cíclico de animação, não é a magia**). Busca de strings `r1xx`:
`main+0x50e..`/`0x7104fabfe0` guarda o **nome da área atual** e muda de `r147_SAVE02` (quadro 1500) para `r147_BATTLE02` (3300+)
em `DanoSo`; é o candidato a `MAP_NAME` (`CEREZA_STATE_ADDRS=...;map_name=0x7104fabfe0`, buffer ≥ 32 bytes). Só uma troca de área
observada: confirmar em outra rota com mudança de mapa.

**Sem endereço ainda** (faltam rotas com o evento): `cereza_magic`, `cheshire_stamina`, `cereza_condition`, `cheshire_condition`,
`item_count`, `map_id`/chaves de capítulo. **Tempo de jogo**: só há relógios do motor (iniciam em valores baixos, contam desde o
boot); o contador do save não apareceu e não há referência conhecida (o menu de carga não mostra as horas).

### Contador de item `main+0x5078e04` (2026-11-30, rota `MagiaSo`, confirmado pelo HUD)

Na rota `MagiaSo` a Cereza coleta um item no quadro ~1500 e o HUD mostra `x87 → x94` (+7). Busca de palavras `u32` iguais a
87 no quadro 1400 e a 94 no 1800: só **2** acertos, ambos estáveis depois (`94`): `main+0x5078e04` e `main+0x507e408`.
**Escrita antes da coleta** (SIGSTOP no quadro 1400, valor `10`): os dois viram `17` depois do +7, são incrementados de forma
independente (nenhum é cópia do outro). **Captura do HUD no quadro 1770**: com `main+0x5078e04` alterado o HUD mostra **`x17`**; com
`main+0x507e408` alterado continua **`x94`** (esse é outro contador, p.ex. total coletado, sem papel no HUD). Fonte do HUD =
`main+0x5078e04` (o mesmo bloco que guarda a cópia da vida `main+0x5078e68`).

Uso: `CEREZA_STATE_ADDRS=...;item_count=0x7105078e04`. Limite: é **a contagem do tipo de item coletado** (ícone de estrelas, material),
não um total do inventário; o tipo muda conforme o item, então o endereço pode ser por item. Magia, estamina do Cheshire e condições
seguem sem endereço (a magia não aparece no HUD, então falta uma referência numérica).

---

## 7. Riscos e limitações

- F0/F1/F2-parcial/F3/F4/F5 e a execução empírica estão implementados (seção 6); **a confirmação
  semântica dos endereços (dano controlado) continua pendente**. As contagens/offsets de save vêm
  de **duas rotas locais** e precisam de mais amostras antes de virar `constexpr`.
- Os globais em `[sdk.state_anchors.candidates]` foram **refutados** por duas execuções reais do
  jogo: são ponteiros/tabelas estáticas, não estado. Não são usados pelo runtime. A descoberta
  deve partir dos endereços observados em `docs/re_notes.md` §9 com uma mudança controlada.
  `state_confirm.py` exige que o leitor seja o **processo-pai** do jogo (`ptrace_scope=1`);
  alternativamente, usar `cereza_sdk_probe_dump` de dentro do processo.
- Um `+1` é ambíguo (tempo e item), e um campo `f32` de vida pode coincidir com outros floats: o
  `diff` ranqueia, não decide semântica. A captura exige confirmação humana antes de produção.
- Os nomes de mapa/capítulo **ao vivo** vêm de tabelas de localização (`CORE_*_%02d/%04d`): o SDK
  pode expor o **ID** com segurança; devolver o texto localizado exige ler os arquivos de mensagem
  do RomFS (fora do escopo atual e sujeito a cleanroom).
- `health`, `stamina`, `ElementType`, `CerezaState`, `CheshireMode` de hoje são valores **sintéticos**;
  ao ligar à memória real, a suíte atual (`sdk_test_gameplay.cpp`) testa a maquete e precisará de
  uma variante "ao vivo" para não dar falso verde.
- Orçamento: `time.cpp` (283) e `memory.cpp` (208) estão perto do teto de 300; a frente F1/F4
  deve criar arquivos novos em vez de engordá-los.
- Cleanroom: `targets/`, `build/`, `userdata/` e `logs/` continuam fora do git; qualquer nova
  assinatura/offset entra como metadado gerado por `tools/qa/extract_symbols.py`.
