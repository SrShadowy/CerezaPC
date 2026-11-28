#include "sdk_test_modules.hpp"
#include "../../SDK/cereza_sdk.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>

namespace cereza::qa {
namespace {

void test_cereza_entity() {
    cereza::CerezaEntity c_entity{};
    assert(!cereza::sdk::cereza_is_holding_cheshire(c_entity));
    assert(cereza::sdk::cereza_can_cast_magic(c_entity, 25.0f));

    cereza::sdk::cereza_set_state(c_entity, cereza::CerezaState::HOLDING_CHESHIRE);
    assert(cereza::sdk::cereza_is_holding_cheshire(c_entity));

    cereza::sdk::cereza_apply_damage(c_entity, 30.0f);
    assert(c_entity.health == 70.0f);

    cereza::sdk::cereza_consume_magic(c_entity, 50.0f);
    assert(c_entity.magic_gauge == 50.0f);
    assert(!cereza::sdk::cereza_can_cast_magic(c_entity, 75.0f));

    cereza::sdk::cereza_restore_health(c_entity, 10.0f);
    assert(c_entity.health == 80.0f);

    cereza::sdk::cereza_restore_health(c_entity, 500.0f);
    assert(c_entity.health == c_entity.max_health);
    cereza::sdk::cereza_apply_damage(c_entity, 500.0f);
    assert(c_entity.health == 0.0f);
}

void test_cheshire_entity() {
    cereza::CheshireEntity ch_entity{};
    assert(!cereza::sdk::cheshire_is_demon_active(ch_entity));

    cereza::sdk::cheshire_set_mode(ch_entity, cereza::CheshireMode::DEMON_MODE);
    assert(cereza::sdk::cheshire_is_demon_active(ch_entity));

    cereza::sdk::cheshire_switch_element(ch_entity, cereza::ElementType::IGNIS);
    assert(std::strcmp(cereza::sdk::cheshire_element_name(ch_entity.element), "Ignis") == 0);
    assert(cereza::sdk::cheshire_can_use_elemental_skill(ch_entity));

    cereza::sdk::cheshire_consume_stamina(ch_entity, 40.0f);
    assert(ch_entity.stamina == 60.0f);
    cereza::sdk::cheshire_restore_stamina(ch_entity, 25.0f);
    assert(ch_entity.stamina == 85.0f);
    cereza::sdk::cheshire_restore_stamina(ch_entity, 500.0f);
    assert(ch_entity.stamina == ch_entity.max_stamina);
}

void test_camera_and_input() {
    cereza::CameraParameters cam{};
    cam.target_position = cereza::Vec3{10.0f, 0.0f, 10.0f, 0.0f};
    cereza::Vec3 eye = cereza::sdk::camera_calculate_eye_position(cam);
    assert(eye.y > 0.0f);
    assert(eye.x > cam.target_position.x);

    cereza::sdk::camera_set_target(cam, cereza::Vec3{0.0f, 0.0f, 0.0f, 0.0f});
    assert(cam.target_position.x == 0.0f && cam.target_position.z == 0.0f);
    assert(cam.eye_position.y > 0.0f);

    const cereza::f32 prev_y = cam.eye_position.y;
    cereza::sdk::camera_set_distance(cam, 24.0f);
    assert(cam.eye_position.y > prev_y);

    cereza::BimanualInputState input{};
    assert(!cereza::sdk::input_has_cereza_movement(input));
    assert(!cereza::sdk::input_has_cheshire_movement(input));

    input.cereza.stick = cereza::Vec2{0.10f, 0.0f};
    assert(!cereza::sdk::input_has_cereza_movement(input));

    input.cereza.stick = cereza::Vec2{0.50f, 0.0f};
    input.cheshire.stick = cereza::Vec2{0.0f, 0.40f};
    assert(cereza::sdk::input_has_cereza_movement(input));
    assert(cereza::sdk::input_has_cheshire_movement(input));

    cereza::Vec2 filtered = cereza::sdk::input_apply_stick_deadzone(cereza::Vec2{0.10f, 0.0f}, 0.15f);
    assert(filtered.x == 0.0f && filtered.y == 0.0f);

    cereza::Vec2 active_filtered = cereza::sdk::input_apply_stick_deadzone(cereza::Vec2{1.0f, 0.0f}, 0.15f);
    assert(std::fabs(active_filtered.x - 1.0f) < 0.001f);

    cereza::sdk::input_reset_state(input);
    assert(!cereza::sdk::input_has_cereza_movement(input));
    assert(!cereza::sdk::input_has_cheshire_movement(input));
}

} // namespace

void run_gameplay_tests() {
    std::cout << "[6/6] Testando Gameplay (Cereza, Cheshire, Câmera, Input) e Gráficos/LOD...\n";
    test_cereza_entity();
    test_cheshire_entity();
    test_camera_and_input();
    std::cout << "  ✅ Entidades Cereza/Cheshire, câmera isométrica e input bimanual validados.\n";
}

} // namespace cereza::qa
