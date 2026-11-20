# Arquitetura — CerezaPC

Este documento descreve a arquitetura pretendida e o pipeline de execução do **CerezaPC** (*Bayonetta Origins: Cereza and the Lost Demon* para PC via Recompilação Estática).

---

## 1. Princípios Arquiteturais

1. **Recompilação Estática (AOT)**:
   - Em vez de emulação JIT, o código de máquina AArch64 é traduzido em tempo de preparação para C.
   - O código C gerado compila diretamente com o runtime do sistema como um binário nativo.
2. **Linux First com Padrões Abertos**:
   - Plataforma de janelas e entrada: **SDL3**.
   - API de renderização direta: **Vulkan 1.3**.
   - Multithreading e sincronização: **POSIX (pthreads, futex, atomics C11)**.
3. **Isolamento de Memória e Otimização para GPUs de Entrada**:
   - Mapeamento explícito de VRAM com transcodificação ASTC → BC7/DXT para manter o consumo abaixo de 1 GB físico.

---

## 2. Subsistemas do Projeto

```
CerezaPC/
├── CLEANROOM.md          # Protocolo mestre de governança em sala limpa
├── ROADMAP.md            # Planejamento das fases de engenharia
├── AGENTS.md             # Regras de engenharia Linux First e limites de código
├── README.md             # Apresentação do projeto e instruções
├── docs/                 # Documentação técnica e relatórios de engenharia reversa
│   ├── architecture.md   # Descrição detalhada da arquitetura
│   └── re_notes.md       # Notas de interfaces estáticas (offsets, SDK, símbolos)
├── config/               # Arquivos de configuração de gráficos e controles (INI)
├── src/
│   ├── runtime/          # Camada HLE do Horizon OS (threads, SVCs, VFS, áudio)
│   ├── nvn/              # Camada de tradução gráfica NVN -> Vulkan 1.3
│   ├── hooks/            # Hooks e pontes C++20 para interoperabilidade
│   ├── additions/        # Recursos extras de PC (FSR, PC menu, Discord RPC)
│   └── launcher/         # Launcher nativo SDL3/Qt6
└── tools/                # Scripts de extração, verificação de dump e lifter
```
