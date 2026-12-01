#include "../../SDK/core/runtime.hpp"
#include "../../SDK/core/memory.hpp"
#include "../../SDK/core/time.hpp"
#include "../../SDK/core/log.hpp"
#include "../../SDK/graphics/model_lod.hpp"
#include "game_anchors.hpp"
#include "offsets.hpp"
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>

namespace cereza::sdk {

namespace {

constexpr size_t SLOT_COUNT = GAME_ADDRESS_COUNT;
constexpr size_t ANCHOR_COUNT = GAME_ANCHOR_COUNT;

std::array<std::atomic<u64>, SLOT_COUNT> g_addresses{};
std::array<std::atomic<u32>, SLOT_COUNT> g_sources{};
std::atomic<bool> g_initialized{false};
std::atomic<bool> g_live{false};

constexpr const char* kAddressNames[SLOT_COUNT] = {
    "time_manager", "clock_override", "tick_frequency", "model_lod_selector",
    "model_manager", "save_manager", "world_state", "cereza_entity",
    "cheshire_entity", "inventory", "play_time", "map_name", "map_id",
    "cereza_health", "cereza_magic", "cereza_condition",
    "cheshire_stamina", "cheshire_condition", "item_count",
};

constexpr const char* kAnchorNames[ANCHOR_COUNT] = {
    "CerezaController", "BehaviorBa", "SAVE:/GameData.dat", "SAVE:/SlotData_%d.dat",
    "SaveDataExecuteThreadLoop", "CORE_CHAPTER_NAME_%02d", "CORE_CHAPTER_%02d",
    "CORE_MAP_NAME_%04d", "CORE_MAP_NAME_%02d%02d", "DisplayTime",
    "Magic_Gauge_HUD", "BehaviorItem_Life", "BehaviorItem_MagicPower",
    "HUD_ITEMOBTAIN_TEXT_%03d", "ConditionPreset",
};

constexpr u64 kAnchorOffsets[ANCHOR_COUNT] = {
    internal::ANCHOR_CEREZA_CONTROLLER_STR,
    internal::ANCHOR_CHESHIRE_BEHAVIOR_STR,
    internal::ANCHOR_SAVE_GAMEDATA_STR,
    internal::ANCHOR_SAVE_SLOTDATA_STR,
    internal::ANCHOR_SAVE_THREAD_FN,
    internal::ANCHOR_CHAPTER_NAME_FMT,
    internal::ANCHOR_CHAPTER_FMT,
    internal::ANCHOR_MAP_NAME_FMT,
    internal::ANCHOR_MAP_NAME_COMPOUND,
    internal::ANCHOR_DISPLAY_TIME,
    internal::ANCHOR_MAGIC_GAUGE_HUD,
    internal::ANCHOR_ITEM_LIFE_BEHAVIOR,
    internal::ANCHOR_ITEM_MAGIC_BEHAVIOR,
    internal::ANCHOR_ITEM_OBTAIN_HUD,
    internal::ANCHOR_CONDITION_PRESET,
};

size_t slot_of(GameAddress id) noexcept {
    return static_cast<size_t>(id);
}

bool valid_address(GameAddress id) noexcept {
    return slot_of(id) < SLOT_COUNT;
}

bool valid_anchor(GameAnchor anchor) noexcept {
    return static_cast<size_t>(anchor) < ANCHOR_COUNT;
}

void store(GameAddress id, u64 vaddr, AddressSource source) noexcept {
    if (!valid_address(id) || vaddr == 0) {
        return;
    }
    const size_t i = slot_of(id);
    g_addresses[i].store(vaddr, std::memory_order_relaxed);
    g_sources[i].store(static_cast<u32>(source), std::memory_order_relaxed);
}

// Capturas empíricas descobertas com o jogo aberto (tools/qa/state_damage.py).
// Os endereços NÃO ficam no código: são metadados gerados na máquina do usuário e
// fornecidos por CEREZA_STATE_ADDRS="cereza_health=0x710...;item_count=0x710...".
// Lido uma única vez no boot (Regra 5.4); nomes são os de runtime_address_name().
void capture_from_env() noexcept {
    const char* spec = std::getenv("CEREZA_STATE_ADDRS");
    if (spec == nullptr || spec[0] == '\0') {
        return;
    }
    const char* cursor = spec;
    while (*cursor != '\0') {
        while (*cursor == ';' || *cursor == ',' || *cursor == ' ') {
            ++cursor;
        }
        if (*cursor == '\0') {
            break;
        }
        const char* equals = std::strchr(cursor, '=');
        if (equals == nullptr) {
            break;
        }
        char name[40]{};
        const size_t name_len = static_cast<size_t>(equals - cursor);
        if (name_len == 0 || name_len >= sizeof name) {
            break;
        }
        std::memcpy(name, cursor, name_len);

        char* end = nullptr;
        const unsigned long long vaddr = std::strtoull(equals + 1, &end, 0);
        if (end != equals + 1 && vaddr != 0) {
            bool matched = false;
            for (size_t i = 0; i < SLOT_COUNT; ++i) {
                if (std::strcmp(name, kAddressNames[i]) == 0) {
                    store(static_cast<GameAddress>(i), vaddr, AddressSource::CAPTURED);
                    log::info("Runtime", "%s capturado de CEREZA_STATE_ADDRS: 0x%llx",
                              name, vaddr);
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                log::warn("Runtime", "CEREZA_STATE_ADDRS: slot desconhecido '%s' ignorado", name);
            }
        }
        cursor = (end != nullptr) ? end : (equals + 1);
        while (*cursor != '\0' && *cursor != ';' && *cursor != ',') {
            ++cursor;
        }
        if (*cursor != '\0') {
            ++cursor;
        }
    }
}

} // namespace

bool runtime_initialize() noexcept {
    if (g_initialized.load(std::memory_order_acquire)) {
        return g_live.load(std::memory_order_relaxed);
    }

    // Os enderecos de layout estatico sao conhecidos mesmo antes do jogo mapear a imagem.
    store(GameAddress::TIME_MANAGER, get_time_manager_vaddr(), AddressSource::STATIC_LAYOUT);
    store(GameAddress::CLOCK_OVERRIDE, get_clock_override_vaddr(), AddressSource::STATIC_LAYOUT);
    store(GameAddress::TICK_FREQUENCY, get_tick_freq_vaddr(), AddressSource::STATIC_LAYOUT);

    // Assinaturas e cadeias de ponteiros so fazem sentido com a memoria guest viva.
    const bool live = is_guest_memory_ready();
    if (live) {
        store(GameAddress::MODEL_LOD_SELECTOR, find_model_lod_selector(), AddressSource::SIGNATURE);
        store(GameAddress::MODEL_MANAGER, get_model_manager_vaddr(), AddressSource::POINTER_CHAIN);
    } else {
        log::warn("Runtime", "memoria guest indisponivel: AOB e cadeias de ponteiros adiados");
    }

    // Vida, itens, mapa e condicoes vêm de descoberta empirica: runtime_capture()
    // direto ou, sem recompilar, CEREZA_STATE_ADDRS lido da maquina do usuario.
    capture_from_env();

    g_live.store(live, std::memory_order_relaxed);
    g_initialized.store(true, std::memory_order_release);
    log::info("Runtime", "inicializado: %u enderecos legiveis de %u (fonte: layout/AOB/captura)",
              runtime_ready_count(), static_cast<unsigned>(SLOT_COUNT));
    return live;
}

void runtime_reset() noexcept {
    for (size_t i = 0; i < SLOT_COUNT; ++i) {
        g_addresses[i].store(0, std::memory_order_relaxed);
        g_sources[i].store(0, std::memory_order_relaxed);
    }
    g_initialized.store(false, std::memory_order_relaxed);
    g_live.store(false, std::memory_order_relaxed);
}

u32 runtime_ready_count() noexcept {
    u32 count = 0;
    for (size_t i = 0; i < SLOT_COUNT; ++i) {
        const u64 vaddr = g_addresses[i].load(std::memory_order_relaxed);
        if (vaddr != 0 && is_guest_addr_readable(vaddr, 4)) {
            ++count;
        }
    }
    return count;
}

const char* runtime_address_name(GameAddress id) noexcept {
    return valid_address(id) ? kAddressNames[slot_of(id)] : "unknown";
}

u64 runtime_resolve(GameAddress id) noexcept {
    if (!valid_address(id)) {
        return 0;
    }
    return g_addresses[slot_of(id)].load(std::memory_order_relaxed);
}

AddressRecord runtime_query(GameAddress id) noexcept {
    AddressRecord record{};
    if (!valid_address(id)) {
        return record;
    }
    const size_t i = slot_of(id);
    record.vaddr = g_addresses[i].load(std::memory_order_relaxed);
    record.source = static_cast<AddressSource>(g_sources[i].load(std::memory_order_relaxed));
    record.readable = record.vaddr != 0 && is_guest_addr_readable(record.vaddr, 4);
    return record;
}

bool runtime_is_ready(GameAddress id) noexcept {
    const AddressRecord record = runtime_query(id);
    return record.vaddr != 0 && record.readable;
}

bool runtime_capture(GameAddress id, u64 guest_vaddr) noexcept {
    if (!valid_address(id) || !is_valid_guest_addr(guest_vaddr)) {
        return false;
    }
    store(id, guest_vaddr, AddressSource::CAPTURED);
    log::info("Runtime", "endereco %s capturado em 0x%llx", runtime_address_name(id),
              static_cast<unsigned long long>(guest_vaddr));
    return true;
}

u64 runtime_read_pointer(u64 guest_vaddr) noexcept {
    u64 pointer = 0;
    return read_guest_u64(guest_vaddr, pointer) ? pointer : 0;
}

bool runtime_probe(u64 guest_vaddr, u64 size) noexcept {
    return is_guest_addr_readable(guest_vaddr, size);
}

u64 runtime_anchor(GameAnchor anchor) noexcept {
    if (!valid_anchor(anchor)) {
        return 0;
    }
    return internal::GUEST_MAIN_MODULE_BASE + kAnchorOffsets[static_cast<size_t>(anchor)];
}

const char* runtime_anchor_name(GameAnchor anchor) noexcept {
    return valid_anchor(anchor) ? kAnchorNames[static_cast<size_t>(anchor)] : "unknown";
}

u64 runtime_find_signature(GameSignature sig) noexcept {
    // shortcut: so a assinatura do seletor de LOD esta catalogada; ampliar quando novas
    // assinaturas forem validadas empiricamente em docs/sdk_game_state_analysis.md.
    switch (sig) {
        case GameSignature::MODEL_LOD_SELECTOR:
            return find_model_lod_selector();
        case GameSignature::COUNT:
            return 0;
    }
    return 0;
}

} // namespace cereza::sdk
