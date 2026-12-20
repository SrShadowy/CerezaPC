#include "sdk_test_modules.hpp"
#include "../../SDK/cereza_sdk.hpp"
#include "../../SDK/cereza_sdk_c.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <stdlib.h>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>

namespace cereza::qa {
namespace {

using cereza::GameAddress;

constexpr cereza::u64 BASE = 0x7183000000ULL;

void test_infos_telemetry() {
    cereza::sdk::clear_guest_regions();
    cereza::sdk::set_guest_memory_base(nullptr);
    cereza::sdk::runtime_reset();

    alignas(16) cereza::u8 block[0x100]{};
    const cereza::u32 health = 2702;
    const cereza::u32 items = 12;
    const cereza::u32 play = 45296;
    const cereza::u32 chapter = 7;
    const cereza::u32 map_id = 42;
    const char area[] = "TO_FOREST";
    std::memcpy(block + 0x00, &health, 4);
    std::memcpy(block + 0x04, &items, 4);
    std::memcpy(block + 0x08, &play, 4);
    std::memcpy(block + 0x0c, &chapter, 4);
    std::memcpy(block + 0x10, &map_id, 4);
    std::memcpy(block + 0x40, area, sizeof area);
    cereza::sdk::map_guest_region(BASE, block, sizeof block);

    assert(cereza::sdk::runtime_capture(GameAddress::CEREZA_HEALTH, BASE + 0x00));
    assert(cereza::sdk::runtime_capture(GameAddress::ITEM_COUNT, BASE + 0x04));
    assert(cereza::sdk::runtime_capture(GameAddress::PLAY_TIME, BASE + 0x08));
    assert(cereza::sdk::runtime_capture(GameAddress::WORLD_STATE, BASE + 0x0c));
    assert(cereza::sdk::runtime_capture(GameAddress::MAP_ID, BASE + 0x10));
    assert(cereza::sdk::runtime_capture(GameAddress::MAP_NAME, BASE + 0x40));

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "cereza_qa";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "sdk_infos_qa.txt").string();

    // O tick e opt-in: sem CEREZA_INFOS_FILE nao deve haver I/O no frame.
    setenv("CEREZA_INFOS_FILE", path.c_str(), 1);
    setenv("WT_INFOS_EVERY_MS", "1", 1);
    setenv("WT_USERDATA", (dir / "infos_qa_userdata").string().c_str(), 1);

    assert(cereza_sdk_infos_write(path.c_str()) == 1);
    char buffer[16384]{};
    std::FILE* file = std::fopen(path.c_str(), "rb");
    assert(file != nullptr);
    const size_t read = std::fread(buffer, 1, sizeof buffer - 1, file);
    std::fclose(file);
    const std::string text(buffer, read);

    assert(text.find("# CerezaPC Infos telemetry") != std::string::npos);
    assert(text.find("cereza_health_valid=1") != std::string::npos);
    assert(text.find("cereza_health=2702.000000") != std::string::npos);
    assert(text.find("item_count=12") != std::string::npos);
    assert(text.find("play_time_hms=12:34:56") != std::string::npos);
    assert(text.find("world_chapter=7") != std::string::npos);
    assert(text.find("world_map_key=CORE_MAP_NAME_0042") != std::string::npos);
    assert(text.find("world_map_name=TO_FOREST") != std::string::npos);
    assert(text.find("saves_slot_count=0") != std::string::npos);
    assert(text.find("addr_cereza_health=") != std::string::npos);
    assert(text.find("magic_gauge_valid=0") != std::string::npos);
    assert(cereza_sdk_infos_write(nullptr) == 0);

    // O tick NAO faz I/O na thread chamante: apaga o arquivo, dispara o tick e espera
    // (limitado) a thread de telemetria recria-lo por tmp + rename atomico.
    std::remove(path.c_str());
    assert(!std::filesystem::exists(path));
    cereza_sdk_infos_tick();                 // bootstrap do registry + escrita assincrona
    bool appeared = false;
    for (int i = 0; i < 200 && !appeared; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        appeared = std::filesystem::exists(path);
    }
    assert(appeared);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));   // worker ja concluiu

    assert(cereza_sdk_infos_write(path.c_str()) == 1);

    // O primeiro tick precisa ter inicializado o registry: os enderecos de layout
    // estatico (time_manager etc.) nao podem continuar zerados na telemetria.
    std::FILE* again = std::fopen(path.c_str(), "rb");
    assert(again != nullptr);
    char after[16384]{};
    const size_t after_read = std::fread(after, 1, sizeof after - 1, again);
    std::fclose(again);
    const std::string bootstrapped(after, after_read);
    assert(bootstrapped.find("addr_time_manager=0\n") == std::string::npos);
    assert(bootstrapped.find("addr_time_manager=7101db5750") != std::string::npos);

    unsetenv("CEREZA_INFOS_FILE");
    unsetenv("WT_INFOS_EVERY_MS");
    unsetenv("WT_USERDATA");
    std::remove(path.c_str());

    cereza::sdk::runtime_reset();
    cereza::sdk::clear_guest_regions();
}

} // namespace

void run_infos_tests() {
    test_infos_telemetry();
    std::cout << "  ✅ Telemetria da página Infos: estado, mundo, saves e endereços validados.\n";
}

} // namespace cereza::qa
