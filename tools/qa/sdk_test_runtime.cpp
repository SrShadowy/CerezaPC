#include "sdk_test_modules.hpp"
#include "../../SDK/cereza_sdk.hpp"
#include "../../SDK/cereza_sdk_c.h"
#include <cassert>
#include <cstring>
#include <cstdlib>
#include <stdlib.h>
#include <iostream>

namespace cereza::qa {
namespace {

using cereza::AddressRecord;
using cereza::AddressSource;
using cereza::GameAddress;
using cereza::GameAnchor;
using cereza::GameSignature;

static_assert(sizeof(AddressRecord) == 16, "AddressRecord deve ser POD de 16 bytes");
static_assert(cereza::GAME_ADDRESS_COUNT == 19, "contagem de GameAddress");
static_assert(cereza::GAME_ANCHOR_COUNT == 15, "contagem de GameAnchor");

constexpr cereza::u64 MAIN = 0x7100000000ULL;
constexpr cereza::u64 SIM_SLOT = 0x7172000000ULL;
constexpr cereza::u64 SIM_MANAGER = 0x7160000000ULL;

void test_names_and_capture() {
    cereza::sdk::clear_guest_regions();
    cereza::sdk::set_guest_memory_base(nullptr);
    cereza::sdk::runtime_reset();

    assert(std::strcmp(cereza::sdk::runtime_address_name(GameAddress::PLAY_TIME), "play_time") == 0);
    assert(std::strcmp(cereza::sdk::runtime_address_name(static_cast<GameAddress>(999)), "unknown") == 0);
    assert(cereza::sdk::runtime_resolve(GameAddress::CEREZA_ENTITY) == 0);

    // Captura empirica: e assim que um endereco achado com o jogo aberto entra no SDK.
    constexpr cereza::u64 captured = 0x7123450000ULL;
    assert(cereza::sdk::runtime_capture(GameAddress::CEREZA_ENTITY, captured));
    assert(cereza::sdk::runtime_resolve(GameAddress::CEREZA_ENTITY) == captured);

    const AddressRecord record = cereza::sdk::runtime_query(GameAddress::CEREZA_ENTITY);
    assert(record.vaddr == captured);
    assert(record.source == AddressSource::CAPTURED);
    assert(!record.readable);

    assert(!cereza::sdk::runtime_capture(GameAddress::CEREZA_ENTITY, 0));
    assert(!cereza::sdk::runtime_capture(static_cast<GameAddress>(999), captured));
}

void test_primitives_and_anchors() {
    alignas(8) cereza::u64 pointer_value = SIM_MANAGER;
    cereza::sdk::map_guest_region(SIM_SLOT, reinterpret_cast<cereza::u8*>(&pointer_value),
                                  sizeof(pointer_value));

    assert(cereza::sdk::runtime_read_pointer(SIM_SLOT) == SIM_MANAGER);
    assert(cereza::sdk::runtime_probe(SIM_SLOT, sizeof(pointer_value)));
    assert(!cereza::sdk::runtime_probe(0x1ULL, 4));

    assert(cereza::sdk::runtime_anchor(GameAnchor::MAP_NAME_FMT) != 0);
    assert(cereza::sdk::runtime_anchor(GameAnchor::MAP_NAME_FMT) !=
           cereza::sdk::runtime_anchor(GameAnchor::CHAPTER_FMT));
    assert(std::strcmp(cereza::sdk::runtime_anchor_name(GameAnchor::SAVE_SLOTDATA_STR),
                       "SAVE:/SlotData_%d.dat") == 0);
    assert(cereza::sdk::runtime_anchor(static_cast<GameAnchor>(999)) == 0);
}

void test_live_initialize() {
    cereza::sdk::clear_guest_regions();
    cereza::sdk::runtime_reset();

    alignas(16) cereza::u8 base_page[0x1000]{};
    alignas(16) cereza::u8 sim_time[0x200]{};
    alignas(8) cereza::u64 manager_ptr = SIM_MANAGER;
    cereza::sdk::map_guest_region(MAIN, base_page, sizeof(base_page));
    cereza::sdk::map_guest_region(cereza::sdk::get_time_manager_vaddr(), sim_time, sizeof(sim_time));
    cereza::sdk::map_guest_region(MAIN + 0x50be1a0ULL,
                                  reinterpret_cast<cereza::u8*>(&manager_ptr), sizeof(manager_ptr));

    assert(cereza::sdk::runtime_initialize());
    assert(cereza::sdk::runtime_resolve(GameAddress::TIME_MANAGER) == cereza::sdk::get_time_manager_vaddr());
    assert(cereza::sdk::runtime_is_ready(GameAddress::TIME_MANAGER));
    assert(cereza::sdk::runtime_resolve(GameAddress::MODEL_MANAGER) == SIM_MANAGER);
    assert(cereza::sdk::runtime_resolve(GameAddress::MODEL_LOD_SELECTOR) == MAIN + 0x142c8d8ULL);
    assert(cereza::sdk::runtime_query(GameAddress::TIME_MANAGER).source == AddressSource::STATIC_LAYOUT);
    assert(cereza::sdk::runtime_find_signature(GameSignature::MODEL_LOD_SELECTOR) == MAIN + 0x142c8d8ULL);
    assert(cereza::sdk::runtime_find_signature(GameSignature::COUNT) == 0);
}

void test_c_bridge() {
    constexpr cereza::u64 captured = 0x7123450004ULL;
    const cereza::u32 id = static_cast<cereza::u32>(GameAddress::PLAY_TIME);
    alignas(8) cereza::u64 pointer_value = SIM_MANAGER;
    cereza::sdk::map_guest_region(SIM_SLOT, reinterpret_cast<cereza::u8*>(&pointer_value),
                                  sizeof(pointer_value));
    assert(cereza_sdk_runtime_capture(id, captured) == 1);
    assert(cereza_sdk_runtime_resolve(id) == captured);
    assert(cereza_sdk_runtime_ready(id) == 0);       // sem regiao mapeada
    assert(cereza_sdk_runtime_probe(SIM_SLOT, 4) == 1);
    assert(cereza_sdk_runtime_anchor(static_cast<cereza::u32>(GameAnchor::MAP_NAME_FMT)) != 0);
    assert(cereza_sdk_runtime_init() == 1);           // ja inicializado, caminho live
    cereza_sdk_runtime_reset();
    assert(cereza_sdk_runtime_resolve(id) == 0);
    cereza::sdk::clear_guest_regions();
}

void test_state_addrs_env() {
    cereza::sdk::clear_guest_regions();
    cereza::sdk::set_guest_memory_base(nullptr);
    cereza::sdk::runtime_reset();

    // Descobertas empíricas entram por variável de ambiente: nenhum offset do dump
    // precisa ser gravado no código (sala limpa).
    setenv("CEREZA_STATE_ADDRS",
           "cereza_health=0x7123450000;item_count=0x7123450010,world_state=0x7123450020", 1);
    (void)cereza::sdk::runtime_initialize();                     // offline é aceitável
    assert(cereza::sdk::runtime_resolve(GameAddress::CEREZA_HEALTH) == 0x7123450000ULL);
    assert(cereza::sdk::runtime_resolve(GameAddress::ITEM_COUNT) == 0x7123450010ULL);
    assert(cereza::sdk::runtime_resolve(GameAddress::WORLD_STATE) == 0x7123450020ULL);
    assert(cereza::sdk::runtime_query(GameAddress::CEREZA_HEALTH).source ==
           cereza::AddressSource::CAPTURED);
    assert(cereza::sdk::runtime_resolve(GameAddress::CEREZA_MAGIC) == 0);

    unsetenv("CEREZA_STATE_ADDRS");
    cereza::sdk::runtime_reset();
    assert(cereza::sdk::runtime_resolve(GameAddress::CEREZA_HEALTH) == 0);
    cereza::sdk::clear_guest_regions();
}

} // namespace

void run_runtime_tests() {
    test_names_and_capture();
    test_primitives_and_anchors();
    test_live_initialize();
    test_c_bridge();
    test_state_addrs_env();
    std::cout << "  ✅ Runtime de endereços: captura, resolução, âncoras, AOB, ponte C e CEREZA_STATE_ADDRS.\n";
}

} // namespace cereza::qa
