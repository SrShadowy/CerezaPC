# Notas de Engenharia Reversa (Especificação de Interfaces)

Este documento registra exclusivamente especificações de interfaces públicas, contagens de segmentos, versões de bibliotecas e assinaturas funcionais descobertas durante a análise do dump legítimo de *Bayonetta Origins: Cereza and the Lost Demon*.

> [!NOTE]
> De acordo com o protocolo [CLEANROOM.md](../CLEANROOM.md), nenhum código binário desmontado ou disassembly proprietário deve ser copiado para este documento. Apenas metadados, tamanhos, hashes, versões de bibliotecas e assinaturas abstratas de chamadas são permitidos.

---

## 1. Identificação do Aplicativo (ExeFS)

| Propriedade | Valor Esperado / Observado |
|---|---|
| **Título** | Bayonetta Origins: Cereza and the Lost Demon |
| **Title ID Base** | `01005A5016556000` *(a confirmar com dump)* |
| **Versão Alvo** | v1.0.0 / Atualizações subsequentes |
| **Arquitetura do Executável** | AArch64 (ARMv8-A Little-Endian) |
| **Nintendo SDK Version** | 15.x / 16.x *(a registrar)* |
| **NVN Version** | NVN API correspondente ao SDK Nintendo |

---

## 2. Segmentos do Executável Principal (`main`)

| Segmento | Offset Inicial | Tamanho Não Comprimido | Descrição |
|---|---|---|---|
| `.text` | *A registrar* | *A registrar* | Código executável do motor |
| `.rodata` | *A registrar* | *A registrar* | Constantes e tabelas estáticas |
| `.data` | *A registrar* | *A registrar* | Dados globais inicializados |
| `.bss` | *A registrar* | *A registrar* | Memória estática não inicializada |

---

## 3. Middleware Identificado

* **Audio**: Audiokinetic Wwise *(versão exata a registrar)*.
* **Física**: Havok Physics / PlatinumGames Internal Collision.
* **Formatos de Arquivo RomFS**: PlatinumGames `.pkz` ou `.dat` containers, shaders compilados Maxwell.
