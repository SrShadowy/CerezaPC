#include "sdk_test_modules.hpp"
#include "../../SDK/cereza_sdk.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <type_traits>

namespace cereza::qa {
namespace {

alignas(16) cereza::u8 s_simulated_guest_memory[0x10000]{};
int s_logged_count = 0;
cereza::sdk::log::Level s_last_level = cereza::sdk::log::Level::DEBUG;

void test_log_callback(cereza::sdk::log::Level level, const char* tag, const char* msg) {
    (void)tag;
    (void)msg;
    s_logged_count++;
    s_last_level = level;
}

void test_abi_layouts() {
    std::cout << "[1/6] Verificando ABI, Alinhamentos e Limites de Memória...\n";
    static_assert(alignof(cereza::Vec2) == 8, "Vec2 deve ter alinhamento de 8 bytes");
    static_assert(alignof(cereza::Vec3) == 16, "Vec3 deve ter alinhamento de 16 bytes");
    static_assert(alignof(cereza::Vec4) == 16, "Vec4 deve ter alinhamento de 16 bytes");
    static_assert(alignof(cereza::Quat) == 16, "Quat deve ter alinhamento de 16 bytes");
    static_assert(alignof(cereza::Mat4) == 16, "Mat4 deve ter alinhamento de 16 bytes");

    static_assert(sizeof(cereza::Vec2) == 8, "Vec2 deve ter tamanho de 8 bytes");
    static_assert(sizeof(cereza::Vec3) == 16, "Vec3 deve ter tamanho de 16 bytes");
    static_assert(sizeof(cereza::Vec4) == 16, "Vec4 deve ter tamanho de 16 bytes");
    static_assert(sizeof(cereza::Quat) == 16, "Quat deve ter tamanho de 16 bytes");
    static_assert(sizeof(cereza::Mat4) == 64, "Mat4 deve ter tamanho de 64 bytes");
    static_assert(sizeof(cereza::GuestTimeSnapshot) == 64, "GuestTimeSnapshot deve ter 64 bytes");
    static_assert(alignof(cereza::GuestTimeSnapshot) == 8, "GuestTimeSnapshot alinhado em 8 bytes");
    static_assert(std::is_trivially_copyable_v<cereza::GuestTimeSnapshot>, "GuestTimeSnapshot deve ser POD");
    static_assert(std::is_standard_layout_v<cereza::GuestTimeSnapshot>, "GuestTimeSnapshot layout padrão");
    std::cout << "  ✅ Structs POD puras com alinhamento SIMD e GuestTimeSnapshot validadas.\n";
}

void test_math_algebra() {
    std::cout << "[2/6] Testando Funções Livres Algébricas (namespace cereza::sdk)...\n";
    cereza::Vec2 v2d{3.0f, 4.0f};
    assert(cereza::sdk::vec2_length_sq(v2d) == 25.0f);
    assert(cereza::sdk::vec2_length(v2d) == 5.0f);
    cereza::Vec2 v2d_norm = cereza::sdk::vec2_normalize(v2d);
    assert(std::fabs(cereza::sdk::vec2_length(v2d_norm) - 1.0f) < 0.0001f);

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

    cereza::Vec4 v4{1.0f, 2.0f, 2.0f, 0.0f};
    assert(cereza::sdk::vec4_length_sq(v4) == 9.0f);
    assert(cereza::sdk::vec4_length(v4) == 3.0f);

    cereza::Quat qid = cereza::sdk::quat_identity();
    assert(qid.w == 1.0f && qid.x == 0.0f && qid.y == 0.0f && qid.z == 0.0f);

    cereza::Mat4 m_ident = cereza::sdk::mat4_identity();
    assert(m_ident.m[0][0] == 1.0f && m_ident.m[1][1] == 1.0f);
    cereza::Mat4 m_mul = cereza::sdk::mat4_multiply(m_ident, m_ident);
    assert(m_mul.m[0][0] == 1.0f && m_mul.m[3][3] == 1.0f);
    std::cout << "  ✅ Funções livres de vetores, quatérnios e matrizes validadas.\n";
}

void test_guest_memory() {
    std::cout << "[3/6] Testando Resolução e Leitura Segura de Memória Guest...\n";
    cereza::sdk::clear_guest_regions();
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

    alignas(16) cereza::u8 sim_region[32]{};
    constexpr cereza::u64 REGION_VADDR = 0x7140000000ULL;
    cereza::sdk::map_guest_region(REGION_VADDR, sim_region, sizeof(sim_region));
    assert(cereza::sdk::is_guest_addr_readable(REGION_VADDR, 8));
    assert(!cereza::sdk::is_guest_addr_readable(REGION_VADDR + sizeof(sim_region) - 2, 8));

    const cereza::u64 marker64 = 0x1122334455667788ULL;
    std::memcpy(sim_region, &marker64, sizeof(marker64));
    cereza::u64 read64 = 0;
    assert(cereza::sdk::read_guest_u64(REGION_VADDR, read64));
    assert(read64 == marker64);

    assert(cereza::sdk::write_guest_f32(REGION_VADDR + 8ULL, 3.25f));
    cereza::f32 read_f32 = 0.0f;
    assert(cereza::sdk::read_guest_f32(REGION_VADDR + 8ULL, read_f32));
    assert(std::fabs(read_f32 - 3.25f) < 0.0001f);

    cereza::sdk::clear_guest_regions();
    cereza::sdk::set_guest_memory_base(nullptr);
    assert(!cereza::sdk::is_guest_memory_ready());
    assert(!cereza::sdk::read_guest_u32(REGION_VADDR, read_val));
    std::cout << "  ✅ Memória guest encapsulada, regiões e limites validados.\n";
}

void test_log_and_storage() {
    std::cout << "[4/6] Testando Sistema de Logs do SDK e Metadados de Save...\n";
    s_logged_count = 0;
    cereza::sdk::log::set_callback(test_log_callback);
    cereza::sdk::log::set_level(cereza::sdk::log::Level::INFO);
    assert(cereza::sdk::log::get_level() == cereza::sdk::log::Level::INFO);
    assert(std::strcmp(cereza::sdk::log::level_to_string(cereza::sdk::log::Level::WARN), "WARN") == 0);

    cereza::sdk::log::debug("TestQA", "Filtrada em nivel INFO");
    assert(s_logged_count == 0);

    cereza::sdk::log::set_level(cereza::sdk::log::Level::DEBUG);
    cereza::sdk::log::debug("TestQA", "Mensagem de depuração de teste empírico");
    assert(s_logged_count == 1);
    assert(s_last_level == cereza::sdk::log::Level::DEBUG);

    cereza::sdk::log::info("TestQA", "Mensagem informativa");
    assert(s_logged_count == 2);
    assert(s_last_level == cereza::sdk::log::Level::INFO);
    cereza::sdk::log::set_callback(nullptr);

    cereza::SaveSlotMetadata slot{};
    slot.slot_index = 1;
    slot.chapter = 3;
    slot.play_time_seconds = 1200.0f;
    slot.is_valid = true;
    assert(cereza::sdk::storage_validate_slot_metadata(slot));
    assert(cereza::sdk::storage_get_slot_path(1) == "SAVE:/SlotData_1");

    slot.chapter = 99;
    assert(!cereza::sdk::storage_validate_slot_metadata(slot));
    cereza::sdk::storage_reset_slot_metadata(slot);
    assert(!slot.is_valid && slot.slot_index == 0);
    std::cout << "  ✅ Logs estruturados e metadados de save validados.\n";
}

} // namespace

void run_core_tests() {
    test_abi_layouts();
    test_math_algebra();
    test_guest_memory();
    test_log_and_storage();
}

} // namespace cereza::qa
