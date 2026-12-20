#include "sdk_test_modules.hpp"
#include "../../SDK/cereza_sdk.hpp"
#include "../../SDK/cereza_sdk_c.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>

namespace cereza::qa {
namespace {

using cereza::GameAddress;

static_assert(sizeof(cereza::GameStateSnapshot) == 36, "GameStateSnapshot deve ser POD de 36 bytes");
static_assert(sizeof(CerezaGameStateSnapshot) == sizeof(cereza::GameStateSnapshot), "ABI C/C++ do GameStateSnapshot");
static_assert(cereza::GAME_ADDRESS_COUNT == 19, "contagem de GameAddress");

constexpr cereza::u64 BASE = 0x7181000000ULL;
constexpr cereza::u64 DUMP_ADDR = 0x7182000000ULL;

void test_play_time_formatter() {
    char out[32]{};
    assert(cereza::sdk::format_play_time(3661, out, sizeof out));
    assert(std::strcmp(out, "01:01:01") == 0);
    assert(cereza::sdk::format_play_time(0, out, sizeof out));
    assert(std::strcmp(out, "00:00:00") == 0);
    assert(!cereza::sdk::format_play_time(0, nullptr, sizeof out));
    assert(!cereza::sdk::format_play_time(0, out, 0));
    assert(!cereza::sdk::format_play_time(0, out, 5));
    assert(cereza_sdk_game_state_play_time(7322, out, sizeof out) == 1);
    assert(std::strcmp(out, "02:02:02") == 0);
}

void test_live_game_state() {
    cereza::sdk::clear_guest_regions();
    cereza::sdk::set_guest_memory_base(nullptr);
    cereza::sdk::runtime_reset();

    // Sem captura, o SDK nao inventa estado.
    const cereza::GameStateSnapshot empty = cereza::sdk::read_game_state();
    assert(!empty.health_valid && !empty.items_valid && !empty.play_time_valid);

    alignas(16) cereza::u8 block[0x100]{};
    // Campos de vitalidade sao u32 na memoria guest (confirmado pela rota de dano).
    const cereza::u32 health = 2702;
    const cereza::u32 magic = 463;
    const cereza::u32 stamina = 3500;
    const cereza::u32 ccond = 3;
    const cereza::u32 chcond = 7;
    const cereza::u32 items = 12;
    const cereza::u32 play = 45296;
    std::memcpy(block + 0x00, &health, 4);
    std::memcpy(block + 0x04, &magic, 4);
    std::memcpy(block + 0x08, &stamina, 4);
    std::memcpy(block + 0x0c, &ccond, 4);
    std::memcpy(block + 0x10, &chcond, 4);
    std::memcpy(block + 0x14, &items, 4);
    std::memcpy(block + 0x18, &play, 4);
    cereza::sdk::map_guest_region(BASE, block, sizeof block);

    assert(cereza::sdk::runtime_capture(GameAddress::CEREZA_HEALTH, BASE + 0x00));
    assert(cereza::sdk::runtime_capture(GameAddress::CEREZA_MAGIC, BASE + 0x04));
    assert(cereza::sdk::runtime_capture(GameAddress::CHESHIRE_STAMINA, BASE + 0x08));
    assert(cereza::sdk::runtime_capture(GameAddress::CEREZA_CONDITION, BASE + 0x0c));
    assert(cereza::sdk::runtime_capture(GameAddress::CHESHIRE_CONDITION, BASE + 0x10));
    assert(cereza::sdk::runtime_capture(GameAddress::ITEM_COUNT, BASE + 0x14));
    assert(cereza::sdk::runtime_capture(GameAddress::PLAY_TIME, BASE + 0x18));

    const cereza::GameStateSnapshot snap = cereza::sdk::read_game_state();
    assert(snap.health_valid && snap.cereza_health == 2702.0f);
    assert(snap.magic_valid && snap.magic_gauge == 463.0f);
    assert(snap.stamina_valid && snap.cheshire_stamina == 3500.0f);
    assert(snap.cereza_cond_valid && snap.cereza_condition == 3);
    assert(snap.cheshire_cond_valid && snap.cheshire_condition == 7);
    assert(snap.items_valid && snap.item_count == 12);
    assert(snap.play_time_valid && snap.play_time_seconds == 45296);

    CerezaGameStateSnapshot c_snap{};
    assert(cereza_sdk_game_state_read(&c_snap) == 1);
    assert(c_snap.health_valid && c_snap.cereza_health == 2702.0f);
    assert(c_snap.items_valid && c_snap.item_count == 12);
    assert(c_snap.play_time_valid && c_snap.play_time_seconds == 45296);
    assert(cereza_sdk_game_state_read(nullptr) == 0);

    char time[16]{};
    assert(cereza::sdk::format_play_time(snap.play_time_seconds, time, sizeof time));

    // -1 (0xFFFFFFFF) e o sentinela de "campo nao inicializado" no boot do jogo:
    // a aba Infos deve mostrar '—', nao 4294967296.
    const cereza::u32 unset = 0xFFFFFFFFu;
    std::memcpy(block + 0x00, &unset, 4);
    assert(!cereza::sdk::read_game_state().health_valid);

    cereza::sdk::runtime_reset();
    cereza::sdk::clear_guest_regions();
}

void test_probe_dump_format() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "cereza_qa";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "sdk_probe_qa.bin").string();

    alignas(16) cereza::u8 region[0x2000]{};
    region[0] = 0x11;
    region[0x1000] = 0x22;
    cereza::sdk::map_guest_region(DUMP_ADDR, region, sizeof region);

    assert(cereza::sdk::probe_dump_region(path.c_str(), DUMP_ADDR, sizeof region) == 2);

    std::FILE* file = std::fopen(path.c_str(), "rb");
    assert(file != nullptr);
    char magic[6]{};
    assert(std::fread(magic, 1, sizeof magic, file) == sizeof magic);
    assert(std::memcmp(magic, "CZSP1\n", sizeof magic) == 0);

    cereza::u8 header[8]{};
    assert(std::fread(header, 1, sizeof header, file) == sizeof header);
    cereza::u64 first_addr = 0;
    for (cereza::u32 i = 0; i < 8; ++i) {
        first_addr |= static_cast<cereza::u64>(header[i]) << (8 * i);
    }
    assert(first_addr == DUMP_ADDR);

    cereza::u8 page[0x1000]{};
    assert(std::fread(page, 1, sizeof page, file) == sizeof page);
    assert(page[0] == 0x11);
    std::fclose(file);

    assert(cereza::sdk::probe_dump_region(nullptr, DUMP_ADDR, 0x1000) == 0);
    assert(cereza_sdk_probe_dump(path.c_str(), DUMP_ADDR, 0x1000) == 1);
    std::remove(path.c_str());
    cereza::sdk::clear_guest_regions();
}

} // namespace

void run_game_state_tests() {
    test_play_time_formatter();
    test_live_game_state();
    test_probe_dump_format();
    std::cout << "  ✅ Estado de jogo: vida/magia/condições/itens/horas e dump CZSP1 validados.\n";
}

} // namespace cereza::qa
