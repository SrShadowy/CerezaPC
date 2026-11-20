#include <iostream>
#include <cassert>
#include "../../SDK/cereza_sdk.hpp"

// Simulação de base de memória para teste unitário
cereza::u8 dummy_memory[0x1000]{};
cereza::u8* cereza::memory::g_guest_memory_base = dummy_memory;

int main() {
    std::cout << "=== Executando Testes de Sanidade do CerezaPC Mini-SDK (C++20) ===\n";

    // 1. Verificação de Alinhamentos e Tamanhos
    static_assert(alignof(cereza::Vec2) == 8, "Vec2 deve ter alinhamento de 8 bytes");
    static_assert(alignof(cereza::Vec3) == 16, "Vec3 deve ter alinhamento de 16 bytes");
    static_assert(alignof(cereza::Vec4) == 16, "Vec4 deve ter alinhamento de 16 bytes");
    static_assert(alignof(cereza::Quat) == 16, "Quat deve ter alinhamento de 16 bytes");
    static_assert(alignof(cereza::Mat4) == 16, "Mat4 deve ter alinhamento de 16 bytes");

    // 2. Teste de Operações de Vetor
    cereza::Vec3 v{3.0f, 4.0f, 0.0f, 0.0f};
    assert(v.length_sq() == 25.0f);
    assert(v.length() == 5.0f);
    std::cout << "✅ Matemática de Vetores validada com sucesso.\n";

    // 3. Teste do Módulo de Tempo
    cereza::time::TimeState tstate{};
    assert(cereza::time::get_target_fps(cereza::time::DrawFrameRateType::FPS_60) == 60.0f);
    assert(cereza::time::get_target_fps(cereza::time::DrawFrameRateType::FPS_120) == 120.0f);
    std::cout << "✅ TimeState e taxas de quadros validadas.\n";

    // 4. Teste de Entidades Cereza e Cheshire
    cereza::player::CerezaEntity c_entity{};
    assert(cereza::player::is_holding_cheshire(c_entity) == false);
    c_entity.state = cereza::player::CerezaState::HOLDING_CHESHIRE;
    assert(cereza::player::is_holding_cheshire(c_entity) == true);

    cereza::cheshire::CheshireEntity ch_entity{};
    assert(cereza::cheshire::is_demon_active(ch_entity) == false);
    ch_entity.mode = cereza::cheshire::CheshireMode::DEMON_MODE;
    assert(cereza::cheshire::is_demon_active(ch_entity) == true);
    std::cout << "✅ Estados de Cereza e Cheshire validados.\n";

    // 5. Teste de Entrada Bimanual
    cereza::input::BimanualInputState input{};
    assert(cereza::input::has_cereza_movement(input) == false);
    input.cereza.stick = cereza::Vec2{0.5f, 0.0f};
    assert(cereza::input::has_cereza_movement(input) == true);
    std::cout << "✅ Input Bimanual validado.\n";

    // 6. Teste de Câmera Isométrica
    cereza::camera::CameraParameters cam{};
    cam.target_position = cereza::Vec3{0.0f, 0.0f, 0.0f, 0.0f};
    cereza::Vec3 eye = cereza::camera::calculate_eye_position(cam);
    assert(eye.y > 0.0f);
    std::cout << "✅ Câmera Isométrica validada.\n";

    std::cout << "🚀 Todos os testes de sanidade do Mini-SDK passaram com sucesso!\n";
    return 0;
}
