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
* **[AstralChain-PC](https://github.com/captainj-sparrow/astral-chain-pc-recomp)**:
  * Implementação de rotinas SIMD/NEON portáteis para x86_64, subsistema de fast-relink e adaptação nativa Linux First (SDL3/POSIX).
* **[Khronos Group](https://www.khronos.org/)**:
  * Especificações formais da API Vulkan 1.3 e formatos de compressão de textura (Khronos Data Format Specification para ASTC e BCn).
* **[suyu / yuzu / Citron](https://github.com)**:
  * Tabelas abertas de opcodes Maxwell e comportamentos públicos de hardware Tegra X1 (sob licença GPL-3.0).

---

## 3. Isenção de Propriedade Intelectual

Nenhum código-fonte ou asset proprietário de **Nintendo Co., Ltd.** ou **PlatinumGames Inc.** está incluído neste repositório.
Todas as marcas registradas, títulos de jogos e nomes de personagens são propriedades exclusivas de seus respectivos detentores de direitos.
