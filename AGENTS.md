# AGENTS.md — Regras Globais de Engenharia (CerezaPC)

Este documento estabelece as regras obrigatórias de engenharia de software, governança de sala limpa e padrões de desenvolvimento para agentes de IA e desenvolvedores que atuam no repositório **CerezaPC**.

O projeto é um port nativo para PC de *Bayonetta Origins: Cereza and the Lost Demon* (Nintendo Switch) baseado em **recompilação estática** (código ARM64 traduzido para C e compilado como binário nativo x86_64), sob a diretriz **LINUX FIRST** (estabilidade, performance e execução direta no Linux via Vulkan 1.3 e SDL3).

---

## 1. Regras Globais Invioláveis

1. **Protocolo Estrito de Sala Limpa (Cleanroom & BYOG)**:
   - **Proibição Absoluta de Conteúdo Proprietário**: É terminantemente proibido versionar dumps de jogos (NSP/XCI/NCA/NSO), chaves (`prod.keys`), firmware, saves ou assets proprietários (texturas, modelos, sons).
   - Todo artefato derivado do jogo é gerado estritamente na máquina local do usuário via pipeline de build e mantido fora do git.
   - Qualquer contribuição que viole este protocolo deve ser imediatamente revertida.
2. **Linux First (Foco Primordial no Linux, Portabilidade via Padrões Abertos)**:
   - O foco primordial de estabilidade, debugging e performance é o ecossistema Linux moderno (Vulkan 1.3, SDL3, POSIX).
   - A portabilidade para Windows é obtida através de padrões abertos (SDL3, Vulkan 1.3, Clang/MinGW), sem uso de APIs proprietárias ou camadas Win32 legadas.
3. **Código Pequeno, Simples e Descomplicado**:
   - **Legibilidade**: Mantenha arquivos e funções pequenos, diretos e autoexplicativos na primeira leitura.
   - **Sem Comentários Redundantes**: Não polua o código com comentários de diff ou explicações óbvias. Comentários devem existir apenas para decisões não triviais de hardware/recompilação ou atalhos técnicos com `// shortcut: <limite>, <quando atualizar>`.
   - **Zero Números Mágicos**: Constantes de configuração, limites de buffers, offsets e dimensões devem ser expressos por `#define`, `enum` ou `constexpr`.
   - **Sem Código Compactado Prejudicial**: Proibido condensar blocos que ocupariam mais de ~4 linhas em uma única linha (como múltiplos statements, blocos `switch/case` ou cadeias `if/else`).
4. **Limites de Tamanho e Modularidade**:
   - Arquivos sob `src/`: meta ideal **≤ 350 linhas**; teto máximo aceitável em contextos altamente coesos **≤ 450 linhas**. Ultrapassando o teto, a decomposição em submódulos é obrigatória.
   - Funções: preferencialmente entre **20 e 40 linhas**, com responsabilidade única.
5. **Fronteira C / C++**:
   - Runtime HLE do Switch (`src/runtime/`) e código traduzido gerado pelo lifter permanecem em **C11** (com headers interoperáveis `extern "C"`).
   - Camada de plataforma, hooks, launcher e extensões utilizam **C++20** moderno com interfaces `extern "C"`.

---

## 2. Segurança e Preservação do Repositório

- **Comandos Destrutivos Proibidos**: Nunca execute comandos destrutivos como `git reset --hard` ou `rm -rf` fora de diretórios temporários ou de compilação local.
- **Isolamento de Branches**: Grandes mudanças arquiteturais devem ser desenvolvidas em branches pontuais ou validadas através de relatórios de progresso antes de mescladas na branch principal.

---

## 3. Agente de Otimização e QA (`cereza-opt`)

O repositório possui um agente especializado configurado em [`.agents/skills/cereza-opt/SKILL.md`](.agents/skills/cereza-opt/SKILL.md). Suas atribuições incluem:
- **Profiling e Diagnóstico de Hardware**: Execução de benchmarks automatizados via `tools/qa/perf_monitor.sh`.
- **Prevenção de Engasgos (Zero Stutter)**: Verificação de pré-compilação antecipada (*AOT Warm-up*) de shaders via `tools/qa/shader_warmup_check.sh`.
- **Sentinela de Memória e Leaks**: Auditoria de crescimento contínuo de VRAM e RAM via `tools/qa/leak_check.sh` (orçamento rígido de VRAM < 1 GB para compatibilidade com GTX 1050 2GB).
- **mini-SDK Limpo (`cereza_sdk`)**: Engenharia reversa "de fora para dentro" documentada em [`docs/roadmap-cereza-sdk.md`](docs/roadmap-cereza-sdk.md).

---

## 4. Critérios de Conclusão (Definition of Done)

Uma tarefa ou módulo é considerado concluído somente quando:
- [ ] O comportamento solicitado foi implementado de forma limpa, estável e eficiente.
- [ ] O código respeita os limites de tamanho (≤ 350 ideal, ≤ 450 máximo), sem números mágicos e sem blocos compactados prejudiciais.
- [ ] Nenhuma dependência proprietária ou binário de dump foi introduzido.
- [ ] A documentação pertinente em `docs/` e o avanço no `ROADMAP.md` foram devidamente atualizados.
