# Notificações e Atribuições (CerezaPC)

O projeto **CerezaPC** é um desenvolvimento independente de interoperabilidade para o jogo *Bayonetta Origins: Cereza and the Lost Demon*. Ele fundamenta-se e expressa profundo reconhecimento às pesquisas abertas do ecossistema de recompilação estática de Nintendo Switch.

---

## 1. Licença Principal

O projeto é distribuído sob a licença **GNU General Public License v3.0 or later (GPL-3.0-or-later)**.
Consulte o arquivo `LICENSE` na raiz para o texto integral dos termos.

---

## 2. Atribuições e Linhagem de Código Aberto

A camada de runtime HLE e a infraestrutura gráfica de tradução NVN → Vulkan inspiram-se e compartilham especificações funcionais abertas das seguintes fontes:

* **[Witch-Time](https://github.com/Zexyen/witch-time)** / **[B2recomp](https://github.com/K0NL)**:
  * Arquitetura de compilação modular, gerenciamento de threads de host e suporte à família de engines PlatinumGames.
* **[ssbu-recomp](https://github.com/Denkishi/ssbu-recomp)**:
  * Runtime HLE para Nintendo Switch Horizon OS e decodificação de texturas baseada nas especificações abertas da Khronos.
* **[AstralChain-PC](https://github.com/SrShadowy/AstralChain-PC)** (*SrShadowy*):
  * Projeto irmão do mesmo autor; base para rotinas SIMD/NEON portáteis para x86_64, subsistema de fast-relink e adaptação nativa Linux First (SDL3/POSIX).
* **[LASRecomp](https://github.com/peiikai/LASRecomp)**:
  * Referências abertas e pioneirismo na recompilação estática de títulos de Nintendo Switch.
* **[Khronos Group](https://www.khronos.org/)**:
  * Especificações formais da API Vulkan 1.3, cabeçalhos Vulkan/VK Video e formatos de compressão de textura (Khronos Data Format Specification para ASTC e BCn).
* **[Eden](https://eden-emu.dev/) / suyu / yuzu / Citron**:
  * Tabelas abertas de opcodes Maxwell e comportamentos públicos de hardware Tegra X1 (sob licença GPL-3.0).

---

## 3. Componentes de Terceiros e Bibliotecas Abertas

* **SDL3 (Simple DirectMedia Layer)**: Janela, entrada de controles e áudio nativo.
* **AMD FidelityFX™ SDK (`ffx_api`, `ffx_fsr1`, `fsr3`)**: Upscaling e pós-processamento gráfico aberto em `src/runtime/third_party/`.
* **SMAA (Enhanced Subpixel Morphological Antialiasing)**: Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro e Diego Gutierrez (Licença MIT, `src/runtime/third_party/smaa/`).
* **stb_truetype**: Sean Barrett — rasterização de fontes TrueType (`src/runtime/third_party/stb_truetype.h`).
* **Marcellus & Source Sans 3**: Fontes tipográficas distribuídas sob a **SIL Open Font License (OFL)** (`src/runtime/third_party/`).

---

## 4. Isenção de Propriedade Intelectual

Nenhum código-fonte ou asset proprietário de **Nintendo Co., Ltd.** ou **PlatinumGames Inc.** está incluído neste repositório.
Todas as marcas registradas, títulos de jogos e nomes de personagens são propriedades exclusivas de seus respectivos detentores de direitos.
