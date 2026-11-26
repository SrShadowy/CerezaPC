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
