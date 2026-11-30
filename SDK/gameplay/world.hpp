#pragma once
#include <cstdint>
#include "../core/types.hpp"

namespace cereza {

// Retrato do estado de mundo lido da memoria guest. Os enderecos sao resolvidos
// pelo modulo de runtime (SDK/core/runtime.hpp); nenhum offset vaza para esta interface.
// Cada endereco capturado e um escalar/string isolado, sem presumir layout de struct
// da engine (docs/sdk_game_state_analysis.md, secao 6).

struct WorldSnapshot {
    u32 chapter{0};
    u32 map_id{0};
    char map_key[32]{};       // "CORE_MAP_NAME_%04d"
    char chapter_key[32]{};   // "CORE_CHAPTER_%02d"
    char map_name[64]{};      // string NUL-terminada lida da guest, se capturada
    bool chapter_valid{false};
    bool map_id_valid{false};
    bool name_valid{false};
    u8 reserved[5]{};
};

namespace sdk {

// Formatadores puros das chaves de localizacao: nao leem memoria guest. O texto
// localizado em si vem das tabelas de mensagem do RomFS (fora deste escopo).
[[nodiscard]] bool format_chapter_key(u32 chapter, char* out, u64 cap) noexcept;
[[nodiscard]] bool format_map_key(u32 map_id, char* out, u64 cap) noexcept;

// Le capitulo, ID e nome do mapa dos enderecos registrados/capturados no runtime.
// Um campo cujo endereco ainda nao foi capturado fica com o flag valid = false.
[[nodiscard]] WorldSnapshot read_world_state() noexcept;

} // namespace sdk
} // namespace cereza
