#include "infos_export.hpp"
#include "../../SDK/core/runtime.hpp"
#include "../../SDK/gameplay/state.hpp"
#include "../../SDK/gameplay/world.hpp"
#include "../../SDK/storage/saves.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <thread>

namespace cereza::sdk {

namespace {

// Cadencia por TEMPO, nao por contagem de quadros: 600 quadros valiam ~10 s a 60 fps,
// mas a 144 fps (frame_rate do graphics.ini) disparavam a cada 4,2 s, dobrando o I/O.
constexpr int DEFAULT_EVERY_MS = 10000;
constexpr const char* DEFAULT_USERDATA = "../userdata";
constexpr u32 MAX_SLOTS = 32;
constexpr size_t MAX_PATH_CHARS = 512;

int g_every_ms = -1;                 // -1 = ambiente ainda nao lido (Regra 5.4)
double g_next_due_ms = 0.0;          // so a thread do jogo toca aqui
bool g_enabled = false;
const char* g_path = nullptr;
const char* g_userdata = nullptr;
std::atomic<bool> g_bootstrapped{false};
std::atomic<bool> g_writing{false};  // no maximo uma escrita assincrona por vez

double monotonic_ms() noexcept {
    return static_cast<double>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

void read_env_once() noexcept {
    if (g_every_ms >= 0) {
        return;                                 // getenv uma unica vez (Regra 5.4)
    }
    const char* path = std::getenv("CEREZA_INFOS_FILE");
    g_enabled = path != nullptr && path[0] != '\0';
    g_path = g_enabled ? path : "";
    const char* user = std::getenv("WT_USERDATA");
    g_userdata = (user != nullptr && user[0] != '\0') ? user : DEFAULT_USERDATA;
    // WT_INFOS_EVERY era "a cada N quadros"; agora e MILISSEGUNDOS e o nome antigo
    // fica como alias para nao quebrar state_confirm.py / sdk_test_infos.cpp.
    const char* every = std::getenv("WT_INFOS_EVERY_MS");
    if (every == nullptr) every = std::getenv("WT_INFOS_EVERY");
    const int parsed = every != nullptr ? std::atoi(every) : 0;
    g_every_ms = parsed > 0 ? parsed : DEFAULT_EVERY_MS;   // ultimo: sinaliza "pronto"
}

void put_valid(std::FILE* out, const char* key, bool valid) noexcept {
    std::fprintf(out, "%s_valid=%d\n", key, valid ? 1 : 0);
}

void put_float(std::FILE* out, const char* key, f32 value, bool valid) noexcept {
    put_valid(out, key, valid);
    std::fprintf(out, "%s=%.6f\n", key, valid ? value : 0.0f);
}

void put_u32(std::FILE* out, const char* key, u32 value, bool valid) noexcept {
    put_valid(out, key, valid);
    std::fprintf(out, "%s=%u\n", key, valid ? value : 0u);
}

void put_text(std::FILE* out, const char* key, const char* value, bool valid) noexcept {
    put_valid(out, key, valid);
    std::fprintf(out, "%s=%s\n", key, valid ? value : "");
}

} // namespace

bool write_infos(const char* path) noexcept {
    read_env_once();
    if (path == nullptr || path[0] == '\0') {
        return false;
    }
    // Escreve num temporario e renomeia: a escrita agora acontece numa thread de
    // telemetria, e o launcher nunca deve ler um arquivo pela metade (o _exit do
    // runtime pode matar a thread no meio do fprintf).
    char tmp[MAX_PATH_CHARS]{};
    const int n = std::snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (n < 0 || static_cast<size_t>(n) >= sizeof tmp) {
        return false;
    }
    std::FILE* out = std::fopen(tmp, "w");
    if (out == nullptr) {
        return false;
    }

    std::fprintf(out, "# CerezaPC Infos telemetry (key=value)\n");
    std::fprintf(out, "updated_unix=%lld\n", static_cast<long long>(std::time(nullptr)));

    const GameStateSnapshot state = read_game_state();
    put_float(out, "cereza_health", state.cereza_health, state.health_valid);
    put_float(out, "magic_gauge", state.magic_gauge, state.magic_valid);
    put_float(out, "cheshire_stamina", state.cheshire_stamina, state.stamina_valid);
    put_u32(out, "cereza_condition", state.cereza_condition, state.cereza_cond_valid);
    put_u32(out, "cheshire_condition", state.cheshire_condition, state.cheshire_cond_valid);
    put_u32(out, "item_count", state.item_count, state.items_valid);
    put_u32(out, "play_time_seconds", state.play_time_seconds, state.play_time_valid);
    char clock[16]{};
    (void)format_play_time(state.play_time_seconds, clock, sizeof clock);
    put_text(out, "play_time_hms", clock, state.play_time_valid);

    const WorldSnapshot world = read_world_state();
    put_u32(out, "world_chapter", world.chapter, world.chapter_valid);
    put_u32(out, "world_map_id", world.map_id, world.map_id_valid);
    put_text(out, "world_map_key", world.map_key, world.map_id_valid);
    put_text(out, "world_chapter_key", world.chapter_key, world.chapter_valid);
    put_text(out, "world_map_name", world.map_name, world.name_valid);

    char save_dir[MAX_PATH_CHARS]{};
    std::snprintf(save_dir, sizeof save_dir, "%s/save", g_userdata);
    const SaveLibrarySnapshot library = storage_read_library(save_dir);
    std::fprintf(out, "saves_slot_count=%u\n", library.slot_count);
    for (u32 i = 0; i < MAX_SLOTS; ++i) {
        SaveSlotSummary summary{};
        if (storage_read_slot_summary(save_dir, i, summary)) {
            std::fprintf(out, "saves_area_%u=%s\n", i, summary.area_name);
        }
    }

    std::fprintf(out, "runtime_ready_count=%u\n", runtime_ready_count());
    for (u32 id = 0; id < GAME_ADDRESS_COUNT; ++id) {
        const GameAddress address = static_cast<GameAddress>(id);
        const u64 vaddr = runtime_resolve(address);
        std::fprintf(out, "addr_%s=%llx\n", runtime_address_name(address),
                     static_cast<unsigned long long>(vaddr));
    }

    std::fclose(out);
    return std::rename(tmp, path) == 0;
}

void infos_tick() noexcept {
    read_env_once();

    // Bootstrap unico do registry de enderecos. h_frame_clock chama este tick em todo
    // quadro, entao e o ponto estavel para resolver layout estatico, AOB e cadeias de
    // ponteiros com a imagem do jogo ja mapeada. Sem isto os addr_* saem todos zero.
    if (!g_bootstrapped.exchange(true, std::memory_order_relaxed)) {
        (void)runtime_initialize();
    }

    if (!g_enabled) {
        return;                                 // sem o launcher, nao ha I/O no frame
    }

    const double now = monotonic_ms();
    if (g_next_due_ms == 0.0) {
        g_next_due_ms = now;                   // primeira amostra ja na inicializacao
    }
    if (now < g_next_due_ms) {
        return;
    }
    g_next_due_ms = now + static_cast<double>(g_every_ms);

    // Nenhum fopen/fsync na thread do jogo (AGENTS.md 5.4): a captura do registry
    // acima fica aqui, mas a leitura de guest memory + a escrita do arquivo vao para
    // uma thread destacada. A criacao da thread publica g_path/g_userdata para ela.
    if (g_writing.exchange(true, std::memory_order_acquire)) {
        return;                                 // a amostra anterior ainda esta sendo escrita
    }
    const char* path = g_path;
    try {
        std::thread([path]() noexcept {
            (void)write_infos(path);
            g_writing.store(false, std::memory_order_release);
        }).detach();
    } catch (...) {
        g_writing.store(false, std::memory_order_release);
    }
}

} // namespace cereza::sdk
