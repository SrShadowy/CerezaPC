# AGENTS.md — Regras Globais de Engenharia (CerezaPC)

Este documento estabelece as regras obrigatórias de engenharia de software, governança de sala limpa e padrões de desenvolvimento para agentes de IA e desenvolvedores que atuam no repositório **CerezaPC**.

O projeto é um port nativo para PC de *Bayonetta Origins: Cereza and the Lost Demon* (Nintendo Switch) baseado em **recompilação estática** (código ARM64 traduzido para C e compilado como binário nativo x86_64), sob a diretriz **LINUX FIRST** (estabilidade, performance e execução direta no Linux via Vulkan 1.3 e SDL3).

---

## 1. Filosofia de Código e Regras Globais Invioláveis

### Regra 1: Sem Código Compactado ou Extra Complexidade
- **Legibilidade em Primeiro Lugar**: O código é livre e deve ser claro e autoexplicativo na primeira leitura.
- **Linhas Curtas Permitidas**: Curtos códigos de confirmação podem ser resumidos em uma única linha (ex: `if (confirm) return ok;`, inicialização de variável direta ou protótipos de função como `[[nodiscard]] Vec3 cross(const Vec3& other) const noexcept;`).
- **Teto Estrito de Compactação**: Qualquer lógica, declaração ou bloco que deveria ocupar **mais de 3 linhas** jamais deve ser compactado em uma linha só. Proibido agrupar múltiplos statements com ponto-e-vírgula, blocos `switch/case` contínuos ou encadeamentos de controle complexos na mesma linha.

### Regra 2: Arquitetura Escalável, Editável e Modulável (Peças de Motor)
- **Peças Independentes**: Considere cada peça do sistema como uma engrenagem quase independente que se conecta com as demais como um motor afinado.
- **Separação Coesa**: Por mais que exista dependência funcional entre subsistemas, classes, estruturas, funções e utilitários devem ser organizados e isolados independentemente em seus respectivos módulos, namespaces e pastas (`core/`, `gameplay/`, `graphics/`, `storage/`, `ui/`, `runner/`).
- **Zero Acoplamento Desnecessário**: Mudanças pontuais em um módulo não devem gerar efeitos colaterais nos demais.

### Regra 3: O Respeito de Orquestra (mini-SDK e Subsistemas)
- **Proibição Absoluta de Header-Only**: O `cereza_sdk` deve seguir estritamente a separação:
  - **Interface**: Arquivos `.hpp` com meta estrita **≤ 120 linhas**.
  - **Implementação**: Arquivos `.cpp` com meta estrita **≤ 300 linhas**.
- **Headers Públicos Puros**: Arquivos `.hpp` em `SDK/` devem conter exclusivamente declarações de structs POD, assinaturas de funções livres (sob `namespace cereza::sdk`) e constantes `constexpr` públicas. Nenhuma lógica de leitura de memória (`mincore`, ponteiros brutos, templates inline complexos) pode vazar para os arquivos `.hpp`.
- **Ocultação de Detalhes de Guest**: Toda resolução de endereços e offsets virtuais (`0x71...`), validação de páginas de memória e manipulação de structs internas do motor PlatinumGames fica estritamente encapsulada nos arquivos `.cpp` da pasta `src/sdk/`.
- **Compilação Incremental Rápida**: Alterar um offset ou assinatura AOB em `src/sdk/*.cpp` deve recompilar **apenas** a unidade de tradução do SDK e relinkar a biblioteca, sem disparar recompilação em cascata nos motores (`src/engines/`) ou no orquestrador (`src/core/`).

---

## 2. Padrões de Plataforma, Sala Limpa e Limites

1. **Protocolo Estrito de Sala Limpa (Cleanroom & BYOG)**:
   - Proibição absoluta de versionar dumps de jogos (NSP/XCI/NCA/NSO), chaves (`prod.keys`), firmware, saves ou assets proprietários.
   - Todo artefato derivado do jogo é gerado estritamente na máquina local do usuário via pipeline de build e mantido fora do git.
2. **Linux First (Padrões Abertos e POSIX)**:
   - Foco primordial no ecossistema Linux moderno (Vulkan 1.3, SDL3, POSIX). Portabilidade para Windows via padrões abertos (SDL3, Vulkan, Clang/MinGW), sem código proprietário Win32 legado.
3. **Fronteira C / C++**:
   - Runtime HLE do Switch (`src/runtime/`) e código traduzido em **C11** (`extern "C"`).
   - SDK, camada de plataforma, hooks, launcher e extensões utilizam **C++20** moderno com interfaces limpas.
4. **Logging Estruturado e Níveis de Log Obrigatórios**:
   - Registro (*logging*) obrigatório de todas as ações de ciclo de vida e operações executadas pelo software e pelo launcher com níveis semânticos: `DEBUG`, `INFO`, `WARN` (ou `WARNING`), `ERROR` e `FATAL` (ou `CRITICAL`).
   - O Launcher registra suas ações em `logs/launcher.log`, no console e na interface gráfica. O runtime C registra via `cereza_log.h` direcionando saídas para `logs/game.log` e console.
5. **Engenharia Reversa Empírica e Garantia Anti-Regressão**:
   - Todo processo de engenharia reversa deve ser conduzido pensando no **SDK** e no **port**.
   - Toda estrutura, offset ou comportamento descoberto deve ser testado de forma **empírica** no projeto via asserções estáticas (`static_assert`) e suíte de testes de sanidade (`tools/qa/sdk_test.sh`).
   - Nenhuma descoberta deve causar regressões: a suíte de testes e o script de auditoria (`tools/qa/audit.sh`) devem permanecer em 100% verde.

---

## 3. Segurança e Preservação do Repositório

- **Comandos Destrutivos Proibidos**: Nunca execute comandos como `git reset --hard` ou `rm -rf` fora de diretórios temporários ou de compilação local.
- **Isolamento de Mudanças**: Grandes mudanças arquiteturais devem manter sempre a estabilidade dos testes e builds existentes.

---

## 4. Agente de Otimização e QA (`cereza-opt`)

O repositório possui um agente especializado configurado em [`.agents/skills/cereza-opt/SKILL.md`](.agents/skills/cereza-opt/SKILL.md). Suas atribuições incluem:
- **Profiling e Diagnóstico de Hardware**: Execução de benchmarks automatizados via `tools/qa/perf_monitor.sh`.
- **Prevenção de Engasgos (Zero Stutter)**: Verificação de pré-compilação antecipada (*AOT Warm-up*) de shaders via `tools/qa/shader_warmup_check.sh`.
- **Sentinela de Memória e Leaks**: Auditoria de crescimento contínuo de VRAM e RAM via `tools/qa/leak_check.sh` (orçamento de VRAM < 1 GB para GTX 1050 2GB).
- **mini-SDK Limpo (`cereza_sdk`)**: Engenharia reversa empírica "de fora para dentro" documentada em [`docs/roadmap-cereza-sdk.md`](docs/roadmap-cereza-sdk.md).
- **Validação Anti-Regressão**: Execução de `tools/qa/sdk_test.sh` e `tools/qa/audit.sh`.

---

## 5. Regras de Arquitetura, Separação e Refatoração de Runtime

Para manter o runtime HLE e a camada de hooks limpos, manuteníveis e de compilação ágil, todo o código em `src/runtime/` e `src/hooks/` deve respeitar os seguintes princípios:

### 5.1 Orçamento Estrutural (Gatilho de Refatoração)
Nenhum arquivo pode crescer indefinidamente como depósito de hooks ou patches. Se um arquivo ultrapassar seu teto, a refatoração é obrigatória antes de adicionar novas features:
- **Orquestradores & Entrypoints (`≤ 300 linhas`):** Coordenam apenas o ciclo de vida, despacho de frames, inicialização e tabelas de exportação ABI. Não contêm lógica de domínio, parsing de structs ou cálculos de hardware (ex: `boot.c`, `game_shim.c`, `game_shim_eh.c`).
- **Motores & Subsistemas de Runtime (`≤ 450 linhas`):** Absorvem a complexidade técnica real (Vulkan/NVN, transcodificação de texturas, sincronização de threads, áudio, tradução de command buffers).
- **Módulos de Hook / Shim por Domínio (`≤ 350 linhas`):** Cada arquivo `hooks_<dominio>.c` agrupa apenas os overrides de um único subsistema do jogo (ex: `input`, `timing`, `ui_aspect`, `gfx_fsr`, `debug`, `geo`).
- **Headers Públicos / Contratos (`≤ 120 linhas`):** Contêm apenas structs POD, assinaturas de funções, macros de ABI e constantes `constexpr`/macros. Proibido colocar implementações pesadas em headers (*No Header-Only*).

### 5.2 Anatomia da Separação (Como Fatiar um Arquivo Monolítico)
Ao refatorar um arquivo grande do runtime ou shim, aplique esta divisão em 4 passos:
1. **Extrair o Contrato Comum (`runtime_abi.h` / `guest_mem.h`):** Centralize macros de exportação (`DLLEXPORT`, `WEAK_FN`), helpers seguros de leitura/escrita em memória guest (`memcpy`-based para respeitar *strict-aliasing*) e a struct `Ctx`.
2. **Isolar Estado Estático por Domínio:** Variáveis globais ou `static` de controle (caches, locks, flags de estado) devem viver exclusivamente dentro do `.c` do domínio que as utiliza.
3. **Transformar o Shim/Main em Casca Fina:** O arquivo principal gerado ou conectado ao *lifter* deve conter apenas o vínculo de exceções/ABI e o despacho de alto nível, delegando o trabalho para unidades de tradução independentes.
4. **Separar Código de Diagnóstico/Teste:** Comandos de debug, dumps de telemetria (`census`, logs de console) e cheats de teste devem ficar isolados em `hooks_debug.c`, permitindo compilação limpa em builds de release.

### 5.3 Fluxo de Dependências e Fronteira de Compilação
- **Unidirecionalidade Estrita:**
  - `Orquestrador` → conhece → `Motores` e `Módulos de Hook`.
  - `Motores / Hooks` → conhecem apenas → `Contratos/Headers POD` e APIs do sistema operacional.
  - **Proibido Inclusão Cruzada:** Um motor ou módulo de hook **nunca** inclui outro motor diretamente. Quando dois subsistemas precisam trocar dados (ex: estado de FSR ou pressão de VRAM), a comunicação ocorre via structs POD explícitas na fronteira ou variáveis atômicas declaradas no contrato comum.
- **Compilação Incremental Rápida:** Alterar a lógica interna de um domínio (`hooks_ui.c` ou `vram_pool.cpp`) deve recompilar **apenas** aquela unidade de tradução e relinkar o binário final, sem disparar recompilação em cascata.

### 5.4 Higiene de Caminho Quente (*Hot Path*) e Memória
- **Zero Alocação Dinâmica no Loop de Frame:** Buffers, tabelas hash de rastreamento e pools de memória devem ser estáticos ou pré-alocados na inicialização.
- **Zero I/O Síncrono no Frame:** Leitura de arquivos de configuração ou variáveis de ambiente (`getenv`) deve ocorrer uma única vez no boot/primeiro acesso e ficar em cache.
- **Constantes Nomeadas:** Endereços virtuais, offsets de structs de guest e máscaras de bits devem ser documentados com `constexpr` ou `#define` descritivos — nunca espalhados como números mágicos repetidos.
- **Atalhos Datados:** Qualquer solução temporária ou limitação conhecida exige o comentário padrão:
  `// shortcut: <limite técnico>, <condição para remover/atualizar>`

### 5.5 Isolamento de Plataforma (Zero Win32 Vazando nos Motores)
- **Proibido `#include <windows.h>` dentro de módulos HLE (`nn::fs`, `nn::os`, `nn::hid`).**
- Toda primitiva de sistema operacional deve passar por uma camada fina de abstração (`src/platform/os_file.h`, `src/platform/os_sync.h` ≤ 150 linhas) com implementação nativa POSIX (`open`/`pread`/`pwrite`, `pthread_mutex_t`, `dirent.h`, `kill(pid, 0)`) no Linux.
- Nenhum código de teste (`*_selftest`) pode residir dentro dos arquivos de runtime em `src/runtime/`; testes vivem exclusivamente em `tests/` e são compilados apenas no alvo de QA.

---

## 6. Critérios de Conclusão (Definition of Done)

Uma tarefa ou módulo é considerado concluído somente quando:
- [ ] O comportamento solicitado foi implementado de forma limpa, estável e eficiente.
- [ ] O código respeita os limites modulares:
  - Headers públicos / contratos `.h`/`.hpp` ≤ 120 linhas;
  - Orquestradores & entrypoints ≤ 300 linhas;
  - Módulos de hook por domínio ≤ 350 linhas;
  - Implementações C++ do SDK ≤ 300 linhas;
  - Motores de runtime ≤ 450 linhas.
- [ ] Nenhuma lógica de leitura de memória guest ou offsets vaza para headers `.hpp` públicos.
- [ ] Não há blocos compactados prejudiciais (qualquer lógica > 3 linhas deve ser expandida de forma legível).
- [ ] Logs com níveis claros foram incorporados nas ações executadas.
- [ ] Nenhuma dependência proprietária ou binário de dump foi introduzido.
- [ ] A suíte de testes empíricos (`tools/qa/sdk_test.sh`) e a auditoria (`tools/qa/audit.sh`) passaram com 100% de sucesso.
- [ ] A documentação pertinente em `docs/` e o avanço no `ROADMAP.md` foram devidamente atualizados.
