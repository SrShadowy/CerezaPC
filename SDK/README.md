# CerezaPC Mini-SDK (`cereza_sdk`)

O **CerezaPC Mini-SDK** é uma camada de desenvolvimento e interoperabilidade limpa em **C++20 (Header-Only)** projetada para permitir inspeção estática, telemetria de performance e hooks nativos no binário recompilado de *Bayonetta Origins: Cereza and the Lost Demon*.

---

## 1. Filosofia Arquitetural: "De Fora para Dentro"

Em vez de decodificar de forma ingênua dezenas de milhares de funções não documentadas (`sub_71...`), o SDK ancora-se nas **fronteiras externas controladas pelo runtime nativo** (memória compartilhada de HID, temporizadores monotônicos POSIX e chamadas Vulkan 1.3), mapeando os caminhos de dados diretamente para structs limpas e portáteis.

---

## 2. Estrutura Modular

```
SDK/
├── cereza_sdk.hpp             # Header raiz unificado
├── symbols.toml               # Mapeamento estático gerado por extract_symbols.py
├── core/
│   ├── types.hpp              # Tipos primitivos, vetores (Vec2, Vec3, Vec4, Quat, Mat4)
│   ├── memory.hpp             # Ponteiros seguros de memória virtual (GMemPtr<T>, 0x71...)
│   └── time.hpp               # DrawFrameRateType, MotionFrameRateType e delta time
├── gameplay/
│   ├── cereza.hpp             # CerezaController, posição, velocidade, feitiços
│   ├── cheshire.hpp           # BehaviorBa, formas elementais (Ignis, Wood, Water, Stone)
│   ├── camera.hpp             # Câmera isométrica 2.5D, CameraOffset e FOV
│   └── input.hpp              # Mapeamento bimanual Joy-Con L/R e KBM
├── graphics/
│   └── render.hpp             # GraphicMode, resolução e perfil Low-VRAM
└── storage/
    └── saves.hpp              # Mapeamento de SAVE:/GameData e SAVE:/SlotData_
```

---

## 3. Exemplo de Uso em C++20

```cpp
#include "cereza_sdk.hpp"
#include <iostream>

void inspect_gameplay(const cereza::player::CerezaEntity& player,
                      const cereza::cheshire::CheshireEntity& buddy) {
    std::cout << "Posição Cereza: (" << player.position.x << ", " 
              << player.position.y << ", " << player.position.z << ")\n";

    if (cereza::cheshire::is_demon_active(buddy)) {
        std::cout << "Cheshire ativo em combate demoníaco!\n";
    }
}
```

---

## 4. Atualização Automática de Símbolos

Para re-escanear o executável e atualizar a tabela estática de offsets:

```bash
./tools/qa/extract_symbols.py
```
