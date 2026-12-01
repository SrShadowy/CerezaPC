# Protocolo e Governança de Sala Limpa (Cleanroom Design)

Este documento estabelece o **protocolo obrigatório de engenharia em sala limpa** (*Cleanroom Reverse Engineering*) para o projeto **CerezaPC** (*Bayonetta Origins: Cereza and the Lost Demon — Recompilação Estática Nativa para PC*).

---

## 1. Princípios Fundamentais

O projeto **CerezaPC** tem como único objetivo a **preservação digital, interoperabilidade de software e execução nativa em computadores pessoais** (Linux entregue; Windows nativo planejado na [Fase 8 do ROADMAP.md](ROADMAP.md)), por meio de recompilação estática de código de máquina e re-implementação limpa de interfaces do sistema operacional.

> Nota de status: este documento citava Windows desde a época em que o runtime derivado do upstream
> era Win32. Com a adoção de **Linux First**, o binário passou a ser apenas ELF/POSIX; a volta ao
> PE é um trabalho novo e está registrado como Fase 8, não como funcionalidade existente.

Para assegurar total conformidade técnica, ética e jurídica, o projeto adota o método consagrado de **Engenharia Reversa em Sala Limpa** (*Clean Room Design*):

1. **Separação de Papéis (Interface vs. Implementação)**:
   - A análise dos executáveis do jogo é estritamente restrita à identificação de **especificações funcionais de interfaces** (assinaturas de chamadas de sistema, estruturas de dados de IPC, constantes de protocolo e formatos de arquivo).
   - O código-fonte presente neste repositório consiste **exclusivamente em implementações originais e independentes** criadas para satisfazer essas especificações públicas e abertas.
2. **Política Rígida de BYOG (*Bring Your Own Game*)**:
   - Este repositório **NÃO contém**, nunca conterá e rejeitará qualquer contribuição que inclua:
     - Código-fonte ou binário proprietário da Nintendo ou PlatinumGames.
     - Dumps de jogos (NSP, XCI, NCA, NSO, NRO).
     - Chaves criptográficas proprietárias (`prod.keys`, `title.keys`, `dev.keys`).
     - Arquivos de firmware ou executáveis originais.
     - Assets gráficos (texturas, modelos `.wmb`, áudio, vídeos).
   - O usuário final é o único responsável por adquirir legalmente sua cópia do jogo, extrair seus arquivos de seu próprio console Nintendo Switch e executar as ferramentas de tradução e geração em sua máquina local.
3. **Isolamento de Artefatos Gerados**:
   - Todo código C resultante da tradução estática do executável do jogo é gerado **exclusivamente em tempo de compilação na máquina do usuário** em diretórios isolados (`build/`, `targets/`, `runtime/gen/`), todos permanentemente bloqueados pelo `.gitignore`.

---

## 2. Marco Jurídico de Interoperabilidade

As atividades deste projeto fundamentam-se nas cláusulas de exceção legal para engenharia reversa com fins de interoperabilidade de sistemas computacionais:

* **Brasil**: *Lei nº 9.609/1998 (Lei de Software)*, Art. 6º, § 2º: Não constitui ofensa aos direitos do titular de programa de computador a descompilação ou engenharia reversa quando necessária para permitir a interoperabilidade de um programa criado de forma independente com outros programas.
* **União Europeia**: *Diretiva 2009/24/CE do Parlamento Europeu e do Conselho*, Artigo 6º (Descompilação): Permite expressamente a reprodução do código e tradução da sua forma quando indispensáveis para obter as informações necessárias à interoperabilidade de um programa de computador criado independentemente.
* **Estados Unidos**: *Digital Millennium Copyright Act (DMCA)*, 17 U.S.C. § 1201(f): Exceção expressa para engenharia reversa para fins de alcançar interoperabilidade entre programas de computador executados legalmente.

---

## 3. Protocolo Operacional para Desenvolvedores e Agentes

Ao contribuir com código para este repositório, cada colaborador e agente de IA deve respeitar as seguintes regras invioláveis:

### Regra 1: Zero Código de Descompilação Direta no Repositório
* É terminantemente proibido copiar e colar trechos de código gerados por ferramentas de descompilação (como Ghidra, IDA Pro ou Binary Ninja) que representem lógica proprietária do motor do jogo ou do Nintendo SDK.
* Ferramentas estáticas devem ser usadas apenas para:
  1. Descobrir nomes de símbolos e convenções de chamada.
  2. Documentar especificações de structs de passagem de parâmetros (ex.: structs de eventos do `nn::os` ou `nn::hid`).
  3. Mapear o layout de comandos NVN para tradução Vulkan.

### Regra 2: Código Original na Camada de Runtime
* Todos os subsistemas em `src/runtime/` (gerenciamento de memória, threads de host, sincronização, drivers de áudio SDL3, tradução de comandos NVN para Vulkan 1.3) devem ser implementados utilizando APIs públicas e abertas:
  * Padrões POSIX / C++20 / C11 no Linux; no alvo PE, primitivas Win32 confinadas a
    `src/platform/*_win.c` (Fase 8.4), sem `<windows.h>` nos módulos HLE.
  * Especificação Khronos Vulkan 1.3.
  * Biblioteca aberta SDL3.

### Regra 3: Transparência e Citação de Fontes Abertas
* Caso estruturas de hardware (como tabelas de opcodes Maxwell, formatos de registradores Tegra X1 ou especificações de compressão ASTC/BCn) sejam referenciadas, a fonte aberta legítima deve ser expressamente creditada em `NOTICE.md` e nos comentários de cabeçalho (ex.: *Khronos Data Format Specification*, especificações públicas de emuladores abertos sob licença compatível como GPLv3, ou documentação de hardware aberta).

---

## 4. Auditoria Contínua de Sala Limpa

O repositório conta com verificação automatizada via scripts de QA para garantir que:
- Nenhuma chave, dump ou hash proprietário seja adicionado à árvore de controle de versão.
- O pipeline de compilação dependa exclusivamente de ferramentas de compilação abertas (Zig Clang, GCC, Rust LLVM).
- Qualquer contribuição que viole este protocolo seja sumariamente revertida e excluída do histórico.
