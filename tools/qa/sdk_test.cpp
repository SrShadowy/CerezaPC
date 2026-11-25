#include <iostream>
#include <cassert>
#include <cmath>
#include <cstring>
#include <type_traits>
#include "../../SDK/cereza_sdk.hpp"

alignas(16) static cereza::u8 s_simulated_guest_memory[0x10000]{};

// Callback para teste empírico do subsistema de log
static int s_logged_count = 0;
static cereza::sdk::log::Level s_last_level = cereza::sdk::log::Level::DEBUG;
static void test_log_callback(cereza::sdk::log::Level level, const char* tag, const char* msg) {
    (void)tag;
    (void)msg;
    s_logged_count++;
    s_last_level = level;
}

int main() {
    std::cout << "===================================================================\n";
    std::cout << "  CerezaPC — Suíte de Testes Empíricos do Mini-SDK (Orquestra C++20)\n";
    std::cout << "===================================================================\n\n";

    // 1. Verificações Estáticas de ABI (Alinhamentos e Tamanhos)
    std::cout << "[1/10] Verificando ABI, Alinhamentos e Limites de Memória...\n";
    static_assert(alignof(cereza::Vec2) == 8,  "Vec2 deve ter alinhamento de 8 bytes");
    static_assert(alignof(cereza::Vec3) == 16, "Vec3 deve ter alinhamento de 16 bytes");
    static_assert(alignof(cereza::Vec4) == 16, "Vec4 deve ter alinhamento de 16 bytes");
    static_assert(alignof(cereza::Quat) == 16, "Quat deve ter alinhamento de 16 bytes");
    static_assert(alignof(cereza::Mat4) == 16, "Mat4 deve ter alinhamento de 16 bytes");

    static_assert(sizeof(cereza::Vec2) == 8,   "Vec2 deve ter tamanho de 8 bytes");
    static_assert(sizeof(cereza::Vec3) == 16,  "Vec3 deve ter tamanho de 16 bytes");
    static_assert(sizeof(cereza::Vec4) == 16,  "Vec4 deve ter tamanho de 16 bytes");
    static_assert(sizeof(cereza::Quat) == 16,  "Quat deve ter tamanho de 16 bytes");
    static_assert(sizeof(cereza::Mat4) == 64,  "Mat4 deve ter tamanho de 64 bytes");
    static_assert(sizeof(cereza::GuestTimeSnapshot) == 64, "GuestTimeSnapshot deve ter 64 bytes");
    static_assert(alignof(cereza::GuestTimeSnapshot) == 8, "GuestTimeSnapshot alinhado em 8 bytes");
    static_assert(std::is_trivially_copyable_v<cereza::GuestTimeSnapshot>, "GuestTimeSnapshot deve ser POD");
    static_assert(std::is_standard_layout_v<cereza::GuestTimeSnapshot>, "GuestTimeSnapshot layout padrão");
    std::cout << "  ✅ Structs POD puras com alinhamento SIMD e GuestTimeSnapshot validadas via static_assert.\n";

    // 2. Teste Empírico de Funções Livres de Vetores e Matrizes
    std::cout << "[2/10] Testando Funções Livres Algébricas (namespace cereza::sdk)...\n";
    cereza::Vec3 v1{3.0f, 4.0f, 0.0f, 0.0f};
    assert(cereza::sdk::vec3_length_sq(v1) == 25.0f);
    assert(cereza::sdk::vec3_length(v1) == 5.0f);

    cereza::Vec3 v1_norm = cereza::sdk::vec3_normalize(v1);
    assert(std::fabs(cereza::sdk::vec3_length(v1_norm) - 1.0f) < 0.0001f);
    assert(std::fabs(v1_norm.x - 0.6f) < 0.0001f);
    assert(std::fabs(v1_norm.y - 0.8f) < 0.0001f);

    cereza::Vec3 v2{0.0f, 1.0f, 0.0f, 0.0f};
    assert(cereza::sdk::vec3_dot(v1, v2) == 4.0f);

    cereza::Vec3 vx{1.0f, 0.0f, 0.0f, 0.0f};
    cereza::Vec3 vy{0.0f, 1.0f, 0.0f, 0.0f};
    cereza::Vec3 vz = cereza::sdk::vec3_cross(vx, vy);
    assert(vz.x == 0.0f && vz.y == 0.0f && vz.z == 1.0f);

    cereza::Mat4 m_ident = cereza::sdk::mat4_identity();
    assert(m_ident.m[0][0] == 1.0f && m_ident.m[1][1] == 1.0f);
    cereza::Mat4 m_mul = cereza::sdk::mat4_multiply(m_ident, m_ident);
    assert(m_mul.m[0][0] == 1.0f && m_mul.m[3][3] == 1.0f);
    std::cout << "  ✅ Funções livres de vetores e matrizes validadas com sucesso.\n";

    // 3. Teste Empírico de Memória Guest Encapsulada
    std::cout << "[3/10] Testando Resolução e Validação de Endereçamento Guest...\n";
    cereza::sdk::set_guest_memory_base(s_simulated_guest_memory);
    assert(cereza::sdk::is_guest_memory_ready());

    assert(!cereza::sdk::is_valid_guest_addr(0x0ULL));
    assert(cereza::sdk::is_valid_guest_addr(0x7100000000ULL));
    assert(cereza::sdk::is_valid_guest_addr(0x7500000000ULL));

    constexpr cereza::u64 TEST_OFFSET = 0x200;
    auto* target_ptr = reinterpret_cast<cereza::u32*>(s_simulated_guest_memory + TEST_OFFSET);
    *target_ptr = 0xCE7E2A;

    cereza::u32 read_val = 0;
    assert(cereza::sdk::read_guest_u32(TEST_OFFSET, read_val));
    assert(read_val == 0xCE7E2A);
    std::cout << "  ✅ Memória guest encapsulada e leitura segura validadas.\n";

    // 4. Teste Empírico de Time-Step e Framerate
    std::cout << "[4/10] Testando Módulo de Tempo e Desacoplamento de Framerate...\n";
    assert(cereza::sdk::get_target_fps(cereza::DrawFrameRateType::FPS_30) == 30.0f);
    assert(cereza::sdk::get_target_fps(cereza::DrawFrameRateType::FPS_60) == 60.0f);
    assert(cereza::sdk::get_target_fps(cereza::DrawFrameRateType::FPS_120) == 120.0f);

    cereza::TimeState tstate{};
    assert(tstate.frame_count == 0);
    cereza::sdk::step_time(tstate, 1.0f / 60.0f);
    assert(tstate.frame_count == 1);
    assert(std::fabs(tstate.delta_time - (1.0f / 60.0f)) < 0.0001f);

    tstate.time_scale = 0.5f;
    cereza::sdk::step_time(tstate, 1.0f / 60.0f);
    assert(std::fabs(tstate.delta_time - (0.5f / 60.0f)) < 0.0001f);

    // Garantia de segurança quando a memória guest real não está mapeada no processo
    cereza::sdk::clear_guest_regions();
    cereza::sdk::set_guest_memory_base(nullptr);
    assert(!cereza::sdk::is_guest_memory_ready());
    cereza::f32 unmapped_dt = 0.0f;
    assert(!cereza::sdk::read_game_delta_time(unmapped_dt));
    assert(!cereza::sdk::read_game_time().valid);

    // Simulação empírica do layout FrameClock / TimeManager do jogo (main.elf)
    alignas(16) cereza::u8 sim_time_mgr[0x200]{};
    alignas(8) cereza::f32 sim_clock_override = -1.0f;
    alignas(8) cereza::u64 sim_tick_freq = 19200000ULL;

    cereza::sdk::map_guest_region(cereza::sdk::get_time_manager_vaddr(), sim_time_mgr, sizeof(sim_time_mgr));
    cereza::sdk::map_guest_region(
        cereza::sdk::get_clock_override_vaddr(),
        reinterpret_cast<cereza::u8*>(&sim_clock_override),
        sizeof(sim_clock_override)
    );
    cereza::sdk::map_guest_region(
        cereza::sdk::get_tick_freq_vaddr(),
        reinterpret_cast<cereza::u8*>(&sim_tick_freq),
        sizeof(sim_tick_freq)
    );
    assert(cereza::sdk::is_guest_addr_readable(cereza::sdk::get_time_manager_vaddr() + 0x110ULL, 4));

    auto write_sim_f32 = [&](cereza::u64 off, cereza::f32 v) {
        std::memcpy(sim_time_mgr + off, &v, sizeof(v));
    };
    auto write_sim_u32 = [&](cereza::u64 off, cereza::u32 v) {
        std::memcpy(sim_time_mgr + off, &v, sizeof(v));
    };
    auto write_sim_u64 = [&](cereza::u64 off, cereza::u64 v) {
        std::memcpy(sim_time_mgr + off, &v, sizeof(v));
    };

    // Cenário A: 60 FPS nominal (frame_step = 1.0, period = 16.6667 ms)
    write_sim_u64(0x108ULL, 123456789ULL);
    write_sim_f32(0x110ULL, 1.0f);
    write_sim_f32(0x11cULL, 1000.0f / 60.0f);
    write_sim_f32(0x120ULL, 1000.0f / 60.0f);
    write_sim_u32(0x124ULL, 1U);
    write_sim_f32(0x184ULL, 42.5f);
    write_sim_u32(0x1a0ULL, 2550U);

    cereza::f32 live_dt = 0.0f;
    assert(cereza::sdk::read_game_delta_time(live_dt));
    assert(std::fabs(live_dt - (1.0f / 60.0f)) < 0.0001f);

    cereza::GuestTimeSnapshot snap = cereza::sdk::read_game_time();
    assert(snap.valid);
    assert(snap.last_tick == 123456789ULL);
    assert(snap.tick_frequency == 19200000ULL);
    assert(snap.main_tick_count == 2550U);
    assert(std::fabs(snap.elapsed_seconds - 42.5f) < 0.0001f);
    assert(std::fabs(snap.delta_seconds - (1.0f / 60.0f)) < 0.0001f);

    // Cenário B: 120 FPS desacoplado (frame_step = 0.5, measured = 8.3333 ms)
    write_sim_f32(0x110ULL, 0.5f);
    write_sim_f32(0x120ULL, 1000.0f / 120.0f);
    cereza::f32 measured_dt = 0.0f;
    assert(cereza::sdk::read_game_delta_time(live_dt));
    assert(cereza::sdk::read_measured_delta_time(measured_dt));
    assert(std::fabs(live_dt - (1.0f / 120.0f)) < 0.0001f);
    assert(std::fabs(measured_dt - (1.0f / 120.0f)) < 0.0001f);

    assert(cereza::sdk::set_game_clock_override(0.5f));
    assert(std::fabs(sim_clock_override - 0.5f) < 0.0001f);
    assert(cereza::sdk::sync_time_state_from_game(tstate));
    assert(tstate.frame_count == 2550ULL);
    assert(tstate.draw_rate == cereza::DrawFrameRateType::FPS_60);
    assert(std::fabs(tstate.delta_time - (1.0f / 120.0f)) < 0.0001f);

    // Restaura estado limpo para o restante da suíte
    cereza::sdk::clear_guest_regions();
    cereza::sdk::set_guest_memory_base(s_simulated_guest_memory);
    std::cout << "  ✅ TimeState, FrameClock vivo e leitura empírica de delta-time validados.\n";

    // 5. Teste Empírico da Entidade e Estados da Cereza
    std::cout << "[5/10] Testando Entidade e Estados da Cereza...\n";
    cereza::CerezaEntity c_entity{};
    assert(!cereza::sdk::cereza_is_holding_cheshire(c_entity));
    assert(cereza::sdk::cereza_can_cast_magic(c_entity, 25.0f));

    cereza::sdk::cereza_set_state(c_entity, cereza::CerezaState::HOLDING_CHESHIRE);
    assert(cereza::sdk::cereza_is_holding_cheshire(c_entity));

    cereza::sdk::cereza_apply_damage(c_entity, 30.0f);
    assert(c_entity.health == 70.0f);

    cereza::sdk::cereza_consume_magic(c_entity, 50.0f);
    assert(c_entity.magic_gauge == 50.0f);

    cereza::sdk::cereza_restore_health(c_entity, 10.0f);
    assert(c_entity.health == 80.0f);
    std::cout << "  ✅ Lógica da protagonista Cereza validada com integridade.\n";

    // 6. Teste Empírico da Entidade Cheshire e Formas Elementais
    std::cout << "[6/10] Testando Entidade do Cheshire e Modos de Combate...\n";
    cereza::CheshireEntity ch_entity{};
    assert(!cereza::sdk::cheshire_is_demon_active(ch_entity));

    cereza::sdk::cheshire_set_mode(ch_entity, cereza::CheshireMode::DEMON_MODE);
    assert(cereza::sdk::cheshire_is_demon_active(ch_entity));

    cereza::sdk::cheshire_switch_element(ch_entity, cereza::ElementType::IGNIS);
    assert(std::strcmp(cereza::sdk::cheshire_element_name(ch_entity.element), "Ignis") == 0);
    assert(cereza::sdk::cheshire_can_use_elemental_skill(ch_entity));

    cereza::sdk::cheshire_consume_stamina(ch_entity, 40.0f);
    assert(ch_entity.stamina == 60.0f);
    std::cout << "  ✅ Estados e mecânicas demoníacas do Cheshire validados.\n";

    // 7. Teste Empírico de Projeção da Câmera Isométrica 2.5D
    std::cout << "[7/10] Testando Câmera Isométrica e Projeção Angular...\n";
    cereza::CameraParameters cam{};
    cam.target_position = cereza::Vec3{10.0f, 0.0f, 10.0f, 0.0f};
    cereza::Vec3 eye = cereza::sdk::camera_calculate_eye_position(cam);
    assert(eye.y > 0.0f);
    assert(eye.x > cam.target_position.x);

    cereza::sdk::camera_set_target(cam, cereza::Vec3{0.0f, 0.0f, 0.0f, 0.0f});
    assert(cam.target_position.x == 0.0f && cam.target_position.z == 0.0f);
    assert(cam.eye_position.y > 0.0f);
    std::cout << "  ✅ Posicionamento trigonométrico da câmera validado.\n";

    // 8. Teste Empírico do Input Bimanual e Deadzones
    std::cout << "[8/10] Testando Entrada Bimanual (Joy-Con L/R e KBM)...\n";
    cereza::BimanualInputState input{};
    assert(!cereza::sdk::input_has_cereza_movement(input));
    assert(!cereza::sdk::input_has_cheshire_movement(input));

    input.cereza.stick = cereza::Vec2{0.10f, 0.0f};
    assert(!cereza::sdk::input_has_cereza_movement(input));

    input.cereza.stick = cereza::Vec2{0.50f, 0.0f};
    assert(cereza::sdk::input_has_cereza_movement(input));

    cereza::Vec2 filtered = cereza::sdk::input_apply_stick_deadzone(cereza::Vec2{0.10f, 0.0f}, 0.15f);
    assert(filtered.x == 0.0f && filtered.y == 0.0f);

    cereza::Vec2 active_filtered = cereza::sdk::input_apply_stick_deadzone(cereza::Vec2{1.0f, 0.0f}, 0.15f);
    assert(std::fabs(active_filtered.x - 1.0f) < 0.001f);
    std::cout << "  ✅ Filtros bimanual e curvas de zona morta validadas.\n";

    // 9. Teste Empírico de Resoluções e Perfil Low-VRAM
    std::cout << "[9/10] Testando Resoluções, Renderização e Perfil Low-VRAM...\n";
    cereza::RenderSettings gfx_settings{};
    assert(!cereza::sdk::gfx_is_low_vram_active(gfx_settings));

    gfx_settings.vram_profile = cereza::VramProfile::LOW_VRAM;
    assert(cereza::sdk::gfx_is_low_vram_active(gfx_settings));

    cereza::u32 w = 0, h = 0;
    cereza::sdk::gfx_set_resolution_scale(gfx_settings, 1.2f);
    cereza::sdk::gfx_compute_effective_resolution(gfx_settings, w, h);
    assert(w == 1920 && h == 1080); // 1600x900 * 1.2 = 1920x1080 Full HD
    std::cout << "  ✅ Cálculo de resolução efetiva e perfis Low-VRAM validados.\n";

    // 10. Teste Empírico de Logging Estruturado e Persistência de Saves
    std::cout << "[10/10] Testando Sistema de Logs do SDK e Metadados de Save...\n";
    cereza::sdk::log::set_callback(test_log_callback);
    cereza::sdk::log::set_level(cereza::sdk::log::Level::DEBUG);

    cereza::sdk::log::debug("TestQA", "Mensagem de depuração de teste empírico");
    assert(s_logged_count == 1);
    assert(s_last_level == cereza::sdk::log::Level::DEBUG);

    cereza::sdk::log::info("TestQA", "Mensagem informativa");
    assert(s_logged_count == 2);
    assert(s_last_level == cereza::sdk::log::Level::INFO);

    cereza::SaveSlotMetadata slot{};
    slot.slot_index = 1;
    slot.chapter = 3;
    slot.play_time_seconds = 1200.0f;
    slot.is_valid = true;
    assert(cereza::sdk::storage_validate_slot_metadata(slot));
    assert(cereza::sdk::storage_get_slot_path(1) == "SAVE:/SlotData_1");
    std::cout << "  ✅ Sistema de Logs e persistência validados com êxito.\n\n";

    std::cout << "===================================================================\n";
    std::cout << "  🚀 100% DOS TESTES EMPÍRICOS PASSARAM! ZERO REGRESSÃO DETECTADA. \n";
    std::cout << "===================================================================\n";
    return 0;
}
