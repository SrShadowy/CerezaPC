# Notas de Engenharia Reversa (Especificação de Interfaces)

Este documento registra exclusivamente especificações de interfaces públicas, contagens de segmentos, versões de bibliotecas e assinaturas funcionais descobertas durante a análise do dump legítimo de *Bayonetta Origins: Cereza and the Lost Demon*.

> [!NOTE]
> De acordo com o protocolo [CLEANROOM.md](../CLEANROOM.md), nenhum código binário desmontado ou disassembly proprietário deve ser copiado para este documento. Apenas metadados, tamanhos, hashes, versões de bibliotecas e assinaturas abstratas de chamadas são permitidos.

---

## 1. Identificação do Aplicativo (ExeFS)

| Propriedade | Valor Identificado | Observações |
|---|---|---|
| **Título** | Bayonetta Origins: Cereza and the Lost Demon | |
| **Title ID Base** | `0100CF5010FEC000` | Verificado no dump |
| **Arquitetura do Executável** | AArch64 (ARMv8-A Little-Endian) | ELF 64-bit LSB (ET_DYN / PIE) |
| **Nintendo SDK Version** | `nnSdk 13.3.2` | **Idêntico ao Bayonetta 3** |
| **NVN Version** | `NVN 13.3.2 (API 55.12)` | **Idêntico ao Bayonetta 3** |
| **Loader (`rtld`)** | Build ID `567cdd4c5251494c5cd70822e3ccc740c190c2b2` | **100% Idêntico ao Bayonetta 3** |
| **SDK (`sdk`)** | Build ID `357efc198e728cb5d55265aff304f03cfc9cc0e3` | **100% Idêntico ao Bayonetta 3** |
| **Main (`main`)** | Build ID `a1ce2940d813acaba84073fdcc103d09caf93ded` | Binário principal do jogo |

---

## 2. Segmentos do Executável Principal (`main`)

| Segmento | Offset Virtual | Tamanho Não Comprimido | Flags ELF | Descrição |
|---|---|---|---|---|
| `.text` | `0x00000000` | `0x1583f70` (22.51 MB) | `R E` | Código de máquina AArch64 do motor |
| `.rodata` | `0x01584000` | `0x0653ef0` (6.32 MB) | `R` | Constantes, tabelas estáticas, DWARF EH |
| `.data` | `0x01bd8000` | `0x018e810` (1.55 MB) | `RW` | Dados globais inicializados e DYNAMIC |
| `.bss` | `0x01d66810` | `0x0338f7f0` (51.56 MB) | `RW` | Memória estática não inicializada |
| **Imagem Total** | — | `0x050f6000` (80.96 MB) | — | Mapeamento virtual unificado |

* **Tratamento de Exceções C++**: `.eh_frame` mapeado entre `0x1a32138` e `0x1a87644` (tamanho `0x5550c`).
* **Dependências Dinâmicas (`DT_NEEDED`)**: Apenas `nnSdk.nss` (não depende de `multimedia.nss`).
* **Símbolos Dinâmicos**: 314 símbolos no total (295 imports do `nnSdk`, 18 exports globais).
* **Relocações**: 183.199 relocações (182.582 relativas, 280 PLT).
* **Ponto de Inicialização**: `DT_INIT` = `0x30`, `DT_INIT_ARRAY` = `0x1d66390` (144 construtores).

---

## 3. Middleware e Formatos de RomFS Identificados

* **Tamanho Total do RomFS**: 2.7 GB (extremamente leve).
* **Formatos de Arquivo RomFS**:
  * Containers `.pkz` da PlatinumGames (comprimidos com Oodle Kraken, idêntico ao Bayonetta 3).
  * Shaders compilados Maxwell em `shader_000.pkz`.
  * Áudio em bancos `sound_000.pkz` a `sound_017.pkz` (Audiokinetic Wwise).
* **Cutscenes / Vídeos**:
  * Formato Bink Video 2 (`.bk2`) em `romfs/movie/` (`event/`, `help/`, `skilltree/`, `title/`, `tutorial/`).
  * O decodificador RAD Bink Video está compilado estaticamente dentro de `main`, eliminando a necessidade de wrappers externos de Stagefright/FFmpeg para playback básico.

---

## 4. Engenharia Reversa Empírica Integrada ao Mini-SDK

Toda constante, offset e abstração funcional descoberta é imediatamente convertida em contratos de código C++20 com `.hpp` e `.cpp` sob `SDK/` e testada empiricamente no projeto:
* **Mapeamento de Símbolos**: `SDK/symbols.toml` gerado via `tools/qa/extract_symbols.py`.
* **Validação de ABI**: Asserções de tamanho e alinhamento `static_assert` para evitar incompatibilidades de ponteiro no espaço guest de 64 bits.
* **Prevenção de Regressões**: A suíte de testes `tools/qa/sdk_test.sh` testa em tempo real cada módulo contra anomalias numéricas ou desvios de estado.

---

## 5. Diagnóstico Empírico de Renderização e Áudio (Vulkan 1.3 / Linux First)

Durante os testes de execução empírica do jogo, foram isolados e corrigidos 4 gargalos de renderização e reprodução:

1. **Volume do Sistema de Áudio (`nn::audio`)**:
   - `nnaudio.c`: A verificação de executável identificava apenas um nome de binário legado. A adição do executável `cereza-game` e padronização do volume para 100% restabeleceu a reprodução completa do Wwise via SDL3.
2. **Artefatos de Macroblocks na Vinheta da Tela de Título**:
   - `tex_decode.c`: A recompressão BC3 apresentava dois defeitos em blocos com alfa uniforme (`mx[3] == mn[3]`) e extremidades de cores equivalentes (`c0 == c1`), gerando códigos mapeados incorretamente para preto transparente. Corrigido o algoritmo de codificação e configurado o padrão `WT_VK_ASTC_BC=0` para manter fidelidade RGBA8 nativa.
3. **Culling / Recorte de Geometria 3D no Driver NVIDIA**:
   - `nvn_vk_draw.c`: Drivers NVIDIA apresentavam incompatibilidade com formatos de profundidade 24-bit (`D24_UNORM` / `D24_UNORM_S8_UINT`) no teste de profundidade inversa. Forçado `VK_FORMAT_D32_SFLOAT` e `D32_SFLOAT_S8_UINT`, eliminando o desaparecimento do cenário 3D e dos personagens.
4. **Inversão de Render Targets Off-screen e Winding Front-Face**:
   - Em Vulkan, a aplicação de viewport negativo (`height = -h`) em render targets off-screen (RTT) invertia as coordenadas de amostragem UV relativas aos shaders originais do Switch.
   - Adicionada distinção entre alvos de janela swapchain e texturas fora de tela (`WT_VK_OFFSCREEN_VP`), mantendo orientação natural e corrigindo a inversão aparente do winding (`frontFace`) sob viewports negativos.

---

## 6. Mapeamento Empírico do Subsistema de Tempo e Delta Time (`cereza::sdk`)

A análise de fronteira dos call sites de `nn::os::GetSystemTick` e `nn::os::GetSystemTickFrequency` em `main` (`build_id = a1ce2940d813acaba84073fdcc103d09caf93ded`) identificou a especificação de layout do singleton `FrameClock` / `TimeManager`:

| Símbolo / Campo | Offset em `main` | Tipo | Descrição Abstrata |
|---|---|---|---|
| `time_manager_obj` | `0x1db5750` | struct | Instância singleton em `.bss` inicializada em `0x146ed9c` e atualizada por frame em `0x146f1b4` |
| `last_tick` | `+0x108` (`0x1db5858`) | `u64` | Último timestamp lido via `nn::os::GetSystemTick()` |
| `frame_step` | `+0x110` (`0x1db5860`) | `f32` | Multiplicador de passo nominal (`1.0f` = 1 frame a 60 Hz; `delta_s = frame_step * (target_period_ms / 1000.0f)`) |
| `owed_step` | `+0x114` (`0x1db5864`) | `f32` | Acumulador fracionário para passos fixos |
| `accum_ms` | `+0x118` (`0x1db5868`) | `f32` | Milissegundos acumulados na janela de medição |
| `target_period_ms` | `+0x11c` (`0x1db586c`) | `f32` | Período alvo configurado (padrão `1000.0f / 60.0f`) |
| `measured_ms` | `+0x120` (`0x1db5870`) | `f32` | Duração real medida do último frame em milissegundos |
| `sample_count` | `+0x124` (`0x1db5874`) | `u32` | Contador de amostras do ciclo atual |
| `elapsed_seconds` | `+0x184` (`0x1db58d4`) | `f32` | Tempo acumulado de simulação em segundos |
| `main_tick_count` | `+0x1a0` (`0x1db58f0`) | `u32` | Contador de iterações do loop principal |
| `clock_override` | `0x1d5bbd8` | `f32` | Override global em `.data` (`-1.0f` desativado; `>= 0.0f` sobrepõe `frame_step`) |
| `tick_frequency` | `0x50ccae8` | `u64` | Frequência do sistema armazenada de `nn::os::GetSystemTickFrequency()` |

Esses offsets estão encapsulados exclusivamente em `src/sdk/offsets.hpp`, `src/sdk/time.cpp` e `SDK/symbols.toml` (via `tools/qa/extract_symbols.py`), mantendo os headers públicos em `SDK/` livres de ponteiros brutos.

## LOD de modelos (2026-11-25)
Encontrado por rastreio dinâmico (`CVK_DRAW_TRACE`, `src/runtime/cvk/cvk_drawtrace.c`), não por padrão do B3:
- **Desenho** (job `f_71011ba620` -> `f_7101424144`): cada item da lista tem um objeto de desenho `P` (pool, reciclado a
  cada quadro): `P+8` a instância, `P+16 -> [0]` o buffer da malha (`+16` array de batches de 28 bytes, `+24` contagem),
  `P+104` primeiro batch, `P+108` número de batches.
- **Preenchimento de `P`**: `f_710142de44(x0 instância, x1 malha, x2 grupo B)` copia `B+52 -> P+104`, `B+56 -> P+108`.
- **Lista por instância**: `f_710142ce6c(instância)` (chamado pelo job paralelo `f_710142cd7c`). Para cada vista
  `V = *(instância+72) + i*32` (câmera, sombras; `instância+80` = número de vistas) e cada grupo de batches
  `L = *(*(instância+8)+168) + j*32` (`+176` = número): o grupo só entra se `instância+48[L[0]] != 0` e, quando
  `L[4] != -1`, se o bit `L[4]` (o **nível de LOD** do grupo) estiver ligado em **`V+12`, a máscara de níveis da vista**.
  Os batches do grupo são `L[8] + k`, k < `L[24]`, com peso de fade por malha em `instância+272`.
- **Seletor**: `f_710142c8d8` (4 chamadas diretas em `f_710142b2bc`, que zera a máscara a cada quadro).
  `x0` tabela de níveis (`+16` = número de níveis), `x2` estado S (`S+0` nível atual, `S+4` nível anterior do
  cross-fade, `S+8`/`S+12` pesos float), `x3` a vista (máscara em `+12`), **`w6` nível forçado**: `>= 0` usa
  `min(w6, níveis)` sem fade e liga o bit na máscara; `< 0` escolhe pela distância (com cross-fade; além da última
  distância, nenhum nível = objeto some).
- Assinatura (primeiras 8 instruções, única no `.text`): `eb2bb96d e923016d f91b00f9 fd7b02a9 fd830091 f85f04a9
  f65705a9 f44f06a9` (`MODEL_LOD_SIG` em `recomp_eh.py`, `k_model_lod_sig` em `hooks_resolve.c`).
- `model_lod = highest`: `h_model_lod` troca `w6 < 0` por `0` e chama o seletor original: o próprio caminho de nível
  forçado do jogo (estado, fade e máscara coerentes). Níveis que o jogo já força ficam como estão.
- **Origem de `w6`** (o chamador `f_710142b2bc`): `w6 = min(G >= 0 ? G : F, *(instância+108))`, com
  `G = *(int32*)(gerente + 848)`, `gerente = *(instância+88)`, `F = *(*(instância+128) + i*... + 12)` (valor do modelo).
  Na rota `ponte`: as 111 instâncias têm o mesmo gerente, `G = -1`, teto `3`, `F = -1`.
- **Gerente**: ponteiro global em `main+0x50be1a0` (`.bss`; lido também por `f_710142faf0`, no mesmo bloco do seletor).
- **O laço principal zera `G` a cada quadro**: `f_7100fe37e4` em `0x7100fe55c0` faz `gerente->G = -1` (constante, não
  copiada de nenhuma configuração; visto com breakpoint de escrita, `CVK_DRAW_TRACE=6`). Escrever `G` de fora (SDK, outra
  thread) corre contra esse reset; aplicar o nível forçado precisa de um ponto dentro do quadro (o hook do seletor).
- Descartado no caminho: buscas estáticas pela forma do B3; `f_71011aaf14` (parser de nomes `LOD0..LOD2`).

## Imagens dos botões (2026-11-26)

- Todo ícone de botão do jogo vem de **uma tira 64 × 2048 RGBA8** (o desenho no alfa, RGB branco; o jogo tinge com a cor
  do vértice), FNV-1a do conteúdo linear `0x8f2353b7a9740c65`. 46 células, uma a cada 44 texels: `−` `B` `A` `Y` `X` `L`
  `R` `ZL` `ZR` `+`, analógico esquerdo (8: parado, ↑ ↓ ← →, ↑↓, ←→, clique), analógico direito (8), direcional (7), setas
  (4), `+` pequeno, barra, e os pontos de onde fica cada botão de face (7). Mapa completo em `src/runtime/prompts_cz.c`.
- O texto **não** carrega os botões: as fontes são páginas BC3 e caches de glifos 256 × 256 BC3 preenchidos antes do primeiro
  uso (não há `WriteTexels` de glifos; os `WriteTexels` do jogo são só quadros de vídeo, formato `0x1`).
- O atlas `core_sys_btn` 256 × 512 que `prompts.c` procura é de outro jogo: aqui não existe.
- Troca: `prompts_cz.c` reconhece a tira no envio (`cvk_tex_sync` → `prompts_cz_upload`), guarda o original e pinta a família
  de `nnpad_button_prompts()` (PlayStation, Xbox, teclado com as teclas do `[keyboard]`); `prompts_tick` repinta quando o
  dispositivo muda e o write watch do cvk reenvia a textura.
- Ferramentas usadas (desligadas por padrão): `CVK_DUMP_TEX=<dir>` (texturas no registro), `CVK_DUMP_TEXELS=<dir>` (cada
  `WriteTexels` e o primeiro envio / reenvios das texturas, `cvk_texdiag.c`), `CVK_UI_TRACE=<dir>` com
  `CVK_UI_TRACE_EVERY=3` (draws de uma tela: textura, posições, UVs, `cvk_uitrace.c`) e `tools/qa/ui_rebuild.py <trace>
  <dir de pngs>`, que reconstrói a tela e lista de que textura e retângulo vem cada quad.

## 7. Âncoras de estado e xrefs de capítulo/mapa (2026-11-29)

Metadados gerados por `tools/qa/extract_symbols.py` (com `tools/qa/state_anchors.py`) a partir do
`main.elf` local e registrados em `SDK/symbols.toml` `[sdk.state_anchors]`; espelhados em
`src/sdk/game_anchors.hpp`, com paridade validada por `tools/qa/anchors_sync.py` no `audit.sh`.

| Chave de localização | Vaddr em `main` | Xrefs (call sites ADRP+ADD/LDR) |
|---|---|---|
| `CORE_CHAPTER_NAME_%02d` | `0x19cbbeb` | `0x1298ef0`, `0x13093c4` |
| `CORE_CHAPTER_%02d` | `0x19e1a5e` | `0x1298ebc`, `0x1309490` |
| `CORE_MAP_NAME_%04d` | `0x19d1eb7` | `0x10c0834`, `0x12af44c`, `0x1311b58` |
| `CORE_MAP_NAME_%02d%02d` | `0x19eb3f6` | 6 (ver `[sdk.state_anchors.xrefs]`) |

Globais próximos a esses xrefs — `0x5039eb0`, `0x5039eb8`, `0x503a0a0`, `0x50419e0`, `0x5041d10`,
`0x5041d48`, `0x5079734` — são **candidatos**, não offsets confirmados: exigem validação empírica com
o jogo aberto antes de virar `constexpr`. Nenhum é usado pelo runtime hoje.

`vaddr = offset de arquivo - 0x1000`, convenção confirmada pelas chamadas `EnsureSaveData` / `MountSaveData`
no `boot_trace.txt` (`x2 = 0x71019bdedf` para `SAVE:/GameData.dat`).

## 8. Método de descoberta empírica por diff de snapshots (2026-11-29)

Para localizar campos de estado (vida, itens, condições, tempo de jogo) sem copiar disassembly:

1. `tools/qa/state_probe.py snapshot` lê a memória guest do processo via `/proc/<pid>/mem` em páginas
   de 4 KiB (ou recebe um dump `CZSP1` de `cereza_sdk_probe_dump`, `SDK/core/probe.hpp`). Cada página
   legível gera um registro `u64 little-endian do endereço + 4096 bytes`; páginas não mapeadas são
   simplesmente omitidas.
2. Dois snapshots com **uma única mudança conhecida** (dano, item, troca de área, ~1 minuto de jogo)
   são comparados palavra a palavra, interpretada como `u32` e como `f32`. Um heap limitado mantém
   apenas os N mais plausíveis, permitindo varrer todo o `.bss` (51,56 MiB) sem acumular milhões de
   resultados.
3. `candidates` cruza o resultado com os 7 globais da seção 7; `--emit-capture` produz linhas
   `runtime_capture(GameAddress::…, 0x…)`. Uma terceira amostra confirma o significado antes de
   qualquer `constexpr`.

Artefatos são **numéricos** e ficam na pasta temporária do sistema (`$TMPDIR/cereza_qa`, fora do git). Nenhum byte de dump ou save é
versionado. `state_probe.py --selftest` valida o algoritmo com memória sintética e roda no `audit.sh`;
um dump gerado pelo SDK foi lido com sucesso pela ferramenta Python na integração ponta a ponta.

## 9. Confirmação empírica com o jogo aberto (2026-11-29)

`tools/qa/state_confirm.py` lança `build/cereza-game` como **processo filho** (exigido por
`ptrace_scope=1`, que só permite ao pai ler `/proc/<pid>/mem`), espera `WT_FRAMELOG=60`
atingir 20 marcas (~1200 quadros, já dentro do gameplay) e tira dois snapshots de
240 páginas (983.040 bytes) em `main+0x5000000..0x50F0000`.

| Execução (rota `fps`) | Frame-marks A → B | 7 candidatos estáticos |
|---|---|---|
| 1 | 20 → 48 (1200 → 2880) | todos inalterados |
| 2 | 21 → 33 (1260 → 1980) | todos inalterados |

Os valores lidos (`0x1D50000`, `0x1D5F000`, `0xFFFFFFFF`, `0`) são **ponteiros/tabelas
estáticas**, não campos de estado. Os 7 globais de `[sdk.state_anchors.candidates]` foram
portanto **refutados** e não devem ser usados como endereços de vida/itens; o catálogo
gerado mantém a seção apenas como registro da tentativa.

**Correção do heurístico**: na primeira execução, ponteiros como `main+0x50cd1b0`
(`896856144 → 896856112`) apareciam no critério `damage` porque sua interpretação `f32`
é um denormal que "cai". `state_probe.py` agora exige `f32 >= 1.0` no ramo float e limita
`u32` a `1e6` em `item`/`time`; `--selftest` cobre o caso. Após a correção, `damage`
passou a listar apenas contadores pequenos e plausíveis.

**Endereços observados mudando (semântica NÃO confirmada)**, reproduzidos nas duas execuções:
contadores decrescentes `main+0x50cd1f4`, `0x50cd1ac`, `0x50cce14`, `0x50ccdcc`,
`0x50be69c`, `0x50be654`, `0x50be464` (ex.: `11 → 9`, `4 → 2`); contadores `+1`
`main+0x50ce17c`, `0x50ca114`; pares de floats `main+0x50dab00/04/08` (ex.: `243.96 → 594.79`).
Nenhum pode ser chamado de HP/itens sem uma **mudança controlada** (dano).

**Rota de dano (2026-11-30)**: o usuário gravou `build/routes/Demage/input.rec` (790 eventos,
~3500 polls) numa batalha. `state_damage.py --route Demage` rodou 3× (100 amostras a 0,5 s);
as duas últimas foram comparadas amostra a amostra. Campos com queda sustentada e
**reproduzíveis**

| Endereço | run2 | run3 | 1ª mudança | Subidas |
|---|---|---|---|---|
| `main+0x50c1eb4` | `2702→2584` | `2702→2584` | @44 / @45 | **0 / 0** |
| `main+0x50c1f2c` | `463→438` | `463→438` | @44 / @45 | 1 / 1 |
| `main+0x50bd4d4` | `1166→784` | `1168→784` | @0 | 0 / 0 |
| `main+0x50c20e8` | `3500→3473` | `3500→3473` | @58 | — |

A amostra 46 concentra 23 campos e a 58, 68 — os eventos de combate. A rota `fps` anterior
não tinha dano (0 candidatos com o filtro estrito), o que valida o detector.
Os campos de vitalidade são **u32** (não `f32`) e usam `0xFFFFFFFF` como sentinela de
"não inicializado" no boot.

**Captura configurável**: `CEREZA_STATE_ADDRS="cereza_health=0x71050c1eb4"` é lido uma vez
em `runtime_initialize()`. Validação real: `addr_cereza_health=71050c1eb4`,
`runtime_ready_count=5` e vida real em `logs/infos.txt` — **nenhum offset de dump versionado**.

**Semântica confirmada (2026-11-30)**: o jogador relatou a cena exata — chega à batalha,
**deixa um inimigo bater na Cereza**, em seguida paralisa outro com magia, **sem chamar o
Cheshire para atacar e sem bater em ninguém**; apenas a Cereza toma dano e as **pétalas
brancas caem**. Portanto **não há vida de inimigo nestes dados**: todos os campos que caem
são da Cereza. `main+0x50c1eb4` = vida; série do golpe −12 @45, −5 @48, −17 @50, −2 @51,
**−80 @52**, −2 @90, sem subidas. `main+0x50bd4d4` (queda rápida −218/−80/−68 em ~1 s) é
o candidato a magia gasta na paralisação; `main+0x50c1f2c` (+1 @54) e `main+0x50c20e8` /
`0x50c0858` (3500, com subidas) são medidores que regeneram, não vida. Esses três seguem
como candidatos, ainda não mapeados a slots — confirmar com o HUD de magia numa rodada curta.

**Validação complementar do runtime (2026-11-29)**: com o `libgame.so` relinkado ao SDK
novo, uma execução real com `CEREZA_INFOS_FILE=logs/infos.txt` produziu telemetria com
`runtime_ready_count=4`, `addr_time_manager=0x7101db5750`,
`addr_clock_override=0x7101d5bbd8`, `addr_tick_frequency=0x71050ccae8` e
`addr_model_lod_selector=0x710142c8d8`. Este último **confirma em produção** que a
assinatura `MODEL_LOD_SELECTOR_SIG` (seção "LOD de modelos") é única e está no offset
esperado do `.text` — o scanner AOB de `memory_scan.cpp` funciona contra o binário real.
Os demais `addr_*` permanecem `0` por não terem endereço capturado, o que é o
comportamento correto.

## Passo fracionário (frame_step) e o consumo no TimeManager — pesquisa em andamento

Contexto: acima de 60 fps o passo por quadro é fracionário (60/144 = 0,417) e a Jeanne do prólogo pisca e a Cereza falha em degraus; entregar só passos inteiros (`WT_INT_STEP`) corrige as animações, mas deixa os QTEs piores. Objetivo: achar quem consome o passo e por que o fracionário quebra.

Estrutura achada em `f_710146f1b4` (relógio, hookado por `h_frame_clock`) e `f_710146f2d0` (derivados):
- `+0x110` frame_step, `+0x114` passo devido, `+0x118` acumulador, `+0x11c` período alvo, `+0x120` ms medidos, `+0x124` u32 contador de quadros acumulados desde o último fechamento do passo (zerado quando o passo é emitido). O hook (`apply_fixed_step`) só reescreve `+0x110/+0x114/+0x118`, não `+0x124`. Hipótese não verificada: o jogo emite o passo no quadro em que `+0x124` fecha, e isso interage com o passo fixo.
- `f_710146f2d0(tm)` (chamado só de `f_7100fc3f78` e `f_7100fdd284`, sobre o singleton em `main+0x1db5750`) multiplica `frame_step` por ~10 pares de fatores e grava os passos derivados por canal (`+0x90…+0x108`). Quem anima lê esses canais, não `+0x110` diretamente.
- **O relógio original nunca entrega passo < 1.** Em `f_710146f1b4`, com `fixed_rate_arg != 0`: `v = (acumulado/quadros)/período − devido`; `v < 1` → passo **1,0** e `devido = 1 − v` (o jogo fica adiantado e paga depois); `1 ≤ v ≤ 2` → passo `v`; `v > 2` → passo **2,0**. O jogo inteiro foi escrito para passos em `[1, 2]`. Acima de 60 fps o hook entrega `0,417` (fracionário) ou, com `WT_INT_STEP`, `0`/`1` — os dois fora desse contrato.
- Consumidores: o canal mais lido é `TM+0xE4` (~2 800 leituras, padrão `dt = obj ? TM+0xE4 : 1.0`, depois `timer −= dt/60`), que funciona com qualquer passo. Há ~81 funções que truncam um valor derivado do passo; as amostradas são legítimas (ângulos, contador de quadros com resto em `f_710141b1e4`). Nenhum consumidor "quebrado" foi isolado estaticamente.
- QTEs: os nomes no binário (`r480_P2_QTE_Charge_Loop_Lv01/Lv02`, `QTE_Stick_Rotate`, `SE_r440_QTE_Button_Input`) mostram QTEs por etapas (carga por níveis, girar o analógico). Hipótese: alguma etapa conta por chamada de update (144/s) e não por `dt`, ou trata `dt == 0` como pausa.
- Achado lateral (tempo de jogo): `f_7100fe37e4` soma `frame_step` em `TM+0x184` (`main+0x1db58d4`), divide por 60 e por 3600 — candidato ao contador de **tempo de jogo** em quadros. Não verificado em execução.
- **Passo pedido pelo laço principal** (2026-12-26, `f_7100ff8728`, chamada do relógio em `0x7100ff8858`): com o bit 23 de `main+0x1db5260` (modo 30 fps) o jogo pede **2,0** por quadro, ou 1,0 se os bits 28 e 30 também estão ligados; com `main+0x50ce174 == 2` (15 fps) pede **4,0**. A unidade é sempre o tick de 60 Hz; quase todo o jogo, gameplay incluído, roda com o bit 23 ligado.
- **Conclusões anteriores sobre QTE e Jeanne invalidadas:** as rotas entregavam `30/fps` (0,208 a 144), menos da metade da velocidade. Os "~4,8 quadros por tick" vistos na rota `QTE` eram efeito disso, e o tick de 0,5 não é o passo do jogo a 60 fps (é 1,0). O tick voltou a 1,0; refazer os testes com rotas regravadas.
- **Jeanne confirmada** (2026-12-26): rota `Jeanne` com os polls reescalados para a velocidade certa, passo fixo. A 60 fps (passo 1,0) e a 120 com ticks inteiros ela corre normal; a 120 com passo 0,5 a pose é normal, mas ela chega atrasada a cada ponto; a 144 (0,417) some do muro. O "pisca" entre quadros não foi capturado. A causa é o passo < 1; a função que o consome mal segue sem isolar.
- Próximo passo (se a última etapa ainda falhar): gravar uma rota parada no QTE que falha e diferenciar a memória entre `WT_INT_STEP` ligado/desligado para achar o medidor da etapa e quem o decrementa.
