#include "sdk_test_modules.hpp"
#include "../../SDK/cereza_sdk.hpp"
#include "../../SDK/cereza_sdk_c.h"
#include <cassert>
#include <cstring>
#include <iostream>

namespace cereza::qa {
namespace {

static_assert(sizeof(cereza::WorldSnapshot) == 144, "WorldSnapshot deve ser POD de 144 bytes");
static_assert(sizeof(CerezaWorldSnapshot) == sizeof(cereza::WorldSnapshot), "ABI C/C++ do WorldSnapshot");
static_assert(cereza::GAME_ADDRESS_COUNT == 19, "contagem de GameAddress");

constexpr cereza::u64 BASE = 0x7180000000ULL;

void test_key_formatters() {
    char key[32]{};
    assert(cereza::sdk::format_chapter_key(3, key, sizeof key));
    assert(std::strcmp(key, "CORE_CHAPTER_03") == 0);
    assert(cereza::sdk::format_map_key(42, key, sizeof key));
    assert(std::strcmp(key, "CORE_MAP_NAME_0042") == 0);
    assert(!cereza::sdk::format_map_key(42, nullptr, sizeof key));
    assert(!cereza::sdk::format_map_key(42, key, 0));
    assert(!cereza::sdk::format_map_key(42, key, 8));       // nao cabe: nao trunca em silencio

    assert(cereza_sdk_world_chapter_key(3, key, sizeof key) == 1);
    assert(std::strcmp(key, "CORE_CHAPTER_03") == 0);
    assert(cereza_sdk_world_map_key(42, key, sizeof key) == 1);
    assert(std::strcmp(key, "CORE_MAP_NAME_0042") == 0);
    assert(cereza_sdk_world_map_key(42, key, 0) == 0);
}

void test_live_world() {
    cereza::sdk::clear_guest_regions();
    cereza::sdk::set_guest_memory_base(nullptr);
    cereza::sdk::runtime_reset();

    // Sem enderecos capturados, nada e valido: o SDK nao inventa estado.
    const cereza::WorldSnapshot empty = cereza::sdk::read_world_state();
    assert(!empty.chapter_valid && !empty.map_id_valid && !empty.name_valid);

    // Cada endereco capturado e um escalar/string isolado (sem layout de struct inventado).
    alignas(16) cereza::u8 block[0x200]{};
    const cereza::u32 chapter = 7;
    const cereza::u32 map_id = 42;
    const char area[] = "TO_FOREST";
    std::memcpy(block + 0x00, &chapter, sizeof(chapter));
    std::memcpy(block + 0x04, &map_id, sizeof(map_id));
    std::memcpy(block + 0x100, area, sizeof(area));
    cereza::sdk::map_guest_region(BASE, block, sizeof(block));

    assert(cereza::sdk::runtime_capture(cereza::GameAddress::WORLD_STATE, BASE + 0x00));
    assert(cereza::sdk::runtime_capture(cereza::GameAddress::MAP_ID, BASE + 0x04));
    assert(cereza::sdk::runtime_capture(cereza::GameAddress::MAP_NAME, BASE + 0x100));

    const cereza::WorldSnapshot snap = cereza::sdk::read_world_state();
    assert(snap.chapter_valid && snap.chapter == 7);
    assert(snap.map_id_valid && snap.map_id == 42);
    assert(snap.name_valid && std::strcmp(snap.map_name, "TO_FOREST") == 0);
    assert(std::strcmp(snap.chapter_key, "CORE_CHAPTER_07") == 0);
    assert(std::strcmp(snap.map_key, "CORE_MAP_NAME_0042") == 0);

    CerezaWorldSnapshot c_snap{};
    assert(cereza_sdk_world_read(&c_snap) == 1);
    assert(c_snap.chapter_valid && c_snap.chapter == 7);
    assert(c_snap.map_id_valid && c_snap.map_id == 42);
    assert(c_snap.name_valid && std::strcmp(c_snap.map_name, "TO_FOREST") == 0);
    assert(std::strcmp(c_snap.map_key, "CORE_MAP_NAME_0042") == 0);
    assert(cereza_sdk_world_read(nullptr) == 0);

    cereza::sdk::runtime_reset();
    cereza::sdk::clear_guest_regions();
}

} // namespace

void run_world_tests() {
    test_key_formatters();
    test_live_world();
    std::cout << "  ✅ Mundo ao vivo: chaves de capítulo/mapa, leitura guest e ponte C validados.\n";
}

} // namespace cereza::qa
