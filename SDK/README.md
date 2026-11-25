# CerezaPC Mini-SDK (`cereza_sdk`)

O **CerezaPC Mini-SDK** é uma camada nativa em **C++20** arquitetada sob o princípio do **Respeito de Orquestra**, com separação estrita entre **Headers Públicos Puros** em `SDK/` (`.hpp` ≤ 120 linhas) e **Implementações Encapsuladas** em `src/sdk/` (`.cpp` ≤ 300 linhas).

---

## 1. Filosofia de Orquestra e Arquitetura de Código

1. **Sem Código Compactado ou Extra Complexidade**:
   - O código é livre e deve ser legível. Códigos curtos de confirmação podem residir em uma linha (ex: `if (confirm) return ok;`), porém qualquer bloco que deveria ocupar mais de 3 linhas é expandido.
2. **Arquitetura Escalável (Peças de Motor)**:
   - Cada domínio (`core/`, `gameplay/`, `graphics/`, `storage/`) atua como uma peça independente que se conecta sem acoplamento desnecessário.
3. **Respeito de Orquestra**:
   - **Proibido Header-Only**: Interfaces em `SDK/` (teto rígido de **120 linhas**) e implementações em `src/sdk/` (teto rígido de **300 linhas**).
   - **Headers Públicos Puros**: Apenas structs POD, assinaturas de funções livres (`namespace cereza::sdk`) e constantes `constexpr`. Zero ponteiros brutos ou templates inlines vazando detalhes do host/guest.
   - **Ocultação de Detalhes de Guest**: Resolução de offsets e validação de páginas de memória do motor PlatinumGames ficam estritamente encapsuladas em `src/sdk/`.
   - **Compilação Incremental Rápida**: Modificar um offset em `src/sdk/*.cpp` recompila apenas essa unidade de tradução em milissegundos.

---

## 2. Estrutura de Diretórios

```
SDK/                           # Headers Públicos Puros (<= 120 linhas cada)
├── cereza_sdk.hpp             # Header raiz agregador público
├── cereza_sdk_c.h             # Entradas em C para o lado C do port (hooks, runtime)
├── CMakeLists.txt             # Configuração para compilação via CMake
├── symbols.toml               # Tabela de símbolos e offsets estáticos
├── core/
│   ├── types.hpp              # Structs POD (Vec2, Vec3, Vec4, Quat, Mat4)
│   ├── memory.hpp             # Contratos de memória guest sem vazamento de ponteiros
│   ├── time.hpp               # TimeState, taxas de FPS, delta-time e passo por tempo real (60 fps)
│   └── log.hpp                # Sistema de log estruturado (DEBUG, INFO, WARN, ERROR, FATAL)
├── gameplay/
│   ├── cereza.hpp             # CerezaEntity (POD) e assinaturas de controle
│   ├── cheshire.hpp           # CheshireEntity (POD) e formas elementais
│   ├── camera.hpp             # CameraParameters (POD) e projeção isométrica
│   └── input.hpp              # Joy-Con L/R e KBM bimanual (POD)
├── graphics/
│   ├── render.hpp             # RenderSettings (POD) e perfil Low-VRAM
│   └── model_lod.hpp          # Detalhe de modelos: seletor de LOD, nível forçado, gerente de modelos
└── storage/
    └── saves.hpp              # SaveSlotMetadata (POD) e caminhos de persistência

src/sdk/                       # Implementação Encapsulada (<= 300 linhas cada)
├── offsets.hpp                # Offsets privados descobertos via engenharia reversa
├── guest_internal.hpp         # Acesso seguro e resolução de memória virtual
├── types.cpp                  # Álgebra linear (comprimento, normalização, dot, cross)
├── memory.cpp                 # Implementação de resolução e validação guest
├── time.cpp                   # Avanço e desacoplamento de framerate
├── log.cpp                    # Formatação de log e canais de saída
├── cereza.cpp                 # Transições de estado e magia
├── cheshire.cpp               # Modos de combate demoníaco e stamina
├── camera.cpp                 # Trigonometria angular (pitch 35°, yaw 45°)
├── input.cpp                  # Curvas de zona morta lineares
├── render.cpp                 # Cálculo de viewport e perfil Low-VRAM
└── saves.cpp                  # Resolução e validação de metadados
```

---

## 3. Compilação Incremental da Biblioteca

Para compilar a biblioteca estática `build/libcereza_sdk.a`:

```bash
./tools/build/build_sdk.sh
```

---

## 4. Validação Empírica (Anti-Regressão)

```bash
./tools/qa/sdk_test.sh
./tools/qa/audit.sh
```
