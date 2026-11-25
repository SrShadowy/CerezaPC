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
