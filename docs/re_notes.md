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
   - `nnaudio.c`: A verificação de executável identificava apenas o binário legado `witch-time-game`. A adição do executável `cereza-game` e padronização do volume para 100% restabeleceu a reprodução completa do Wwise via SDL3.
2. **Artefatos de Macroblocks na Vinheta da Tela de Título**:
   - `tex_decode.c`: A recompressão BC3 apresentava dois defeitos em blocos com alfa uniforme (`mx[3] == mn[3]`) e extremidades de cores equivalentes (`c0 == c1`), gerando códigos mapeados incorretamente para preto transparente. Corrigido o algoritmo de codificação e configurado o padrão `WT_VK_ASTC_BC=0` para manter fidelidade RGBA8 nativa.
3. **Culling / Recorte de Geometria 3D no Driver NVIDIA**:
   - `nvn_vk_draw.c`: Drivers NVIDIA apresentavam incompatibilidade com formatos de profundidade 24-bit (`D24_UNORM` / `D24_UNORM_S8_UINT`) no teste de profundidade inversa. Forçado `VK_FORMAT_D32_SFLOAT` e `D32_SFLOAT_S8_UINT`, eliminando o desaparecimento do cenário 3D e dos personagens.
4. **Inversão de Render Targets Off-screen e Winding Front-Face**:
   - Em Vulkan, a aplicação de viewport negativo (`height = -h`) em render targets off-screen (RTT) invertia as coordenadas de amostragem UV relativas aos shaders originais do Switch.
   - Adicionada distinção entre alvos de janela swapchain e texturas fora de tela (`WT_VK_OFFSCREEN_VP`), mantendo orientação natural e corrigindo a inversão aparente do winding (`frontFace`) sob viewports negativos.
