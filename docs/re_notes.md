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
