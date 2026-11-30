#include "../../SDK/core/time.hpp"
#include "../../SDK/core/memory.hpp"
#include "offsets_time.hpp"
#include <cmath>

namespace cereza::sdk {

namespace {

f32 compute_effective_delta(f32 frame_step, f32 target_period_ms) noexcept {
    if (!std::isfinite(frame_step) || frame_step < 0.0f) {
        return 1.0f / internal::TIME_NOMINAL_FPS;
    }
    if (std::isfinite(target_period_ms) && target_period_ms > 0.0f) {
        return frame_step * (target_period_ms / 1000.0f);
    }
    return frame_step / internal::TIME_NOMINAL_FPS;
}

DrawFrameRateType infer_draw_rate(f32 target_period_ms) noexcept {
    if (!std::isfinite(target_period_ms) || target_period_ms <= 0.0f) {
        return DrawFrameRateType::DYNAMIC;
    }
    const f32 hz = 1000.0f / target_period_ms;
    if (std::fabs(hz - 30.0f) < 1.5f) {
        return DrawFrameRateType::FPS_30;
    }
    if (std::fabs(hz - 60.0f) < 2.0f) {
        return DrawFrameRateType::FPS_60;
    }
    if (std::fabs(hz - 120.0f) < 4.0f) {
        return DrawFrameRateType::FPS_120;
    }
    return DrawFrameRateType::DYNAMIC;
}

} // namespace

f32 get_target_fps(DrawFrameRateType type) noexcept {
    switch (type) {
        case DrawFrameRateType::FPS_30:  return 30.0f;
        case DrawFrameRateType::FPS_60:  return 60.0f;
        case DrawFrameRateType::FPS_120: return 120.0f;
        case DrawFrameRateType::DYNAMIC: return 0.0f;
    }
    return 60.0f;
}

f32 compute_delta_time(DrawFrameRateType type, f32 scale) noexcept {
    const f32 target = get_target_fps(type);
    if (target > 0.0f) {
        return (1.0f / target) * scale;
    }
    return (1.0f / internal::TIME_NOMINAL_FPS) * scale;
}

void step_time(TimeState& state, f32 measured_dt) noexcept {
    state.frame_count++;
    state.unscaled_delta = measured_dt;

    if (state.motion_rate == MotionFrameRateType::FIXED_60) {
        state.delta_time = (1.0f / 60.0f) * state.time_scale;
    } else if (state.motion_rate == MotionFrameRateType::FIXED_30) {
        state.delta_time = (1.0f / 30.0f) * state.time_scale;
    } else {
        state.delta_time = measured_dt * state.time_scale;
    }
}

void set_target_draw_rate(TimeState& state, DrawFrameRateType rate) noexcept {
    state.draw_rate = rate;
}

bool is_variable_rate(DrawFrameRateType type) noexcept {
    return type == DrawFrameRateType::DYNAMIC;
}

u64 get_time_manager_vaddr() noexcept {
    return internal::GUEST_MAIN_MODULE_BASE + internal::TIME_MANAGER_OFFSET;
}

u64 get_clock_override_vaddr() noexcept {
    return internal::GUEST_MAIN_MODULE_BASE + internal::TIME_CLOCK_OVERRIDE_OFFSET;
}

u64 get_tick_freq_vaddr() noexcept {
    return internal::GUEST_MAIN_MODULE_BASE + internal::TIME_TICK_FREQ_OFFSET;
}

GuestTimeSnapshot read_game_time() noexcept {
    GuestTimeSnapshot snap{};
    const u64 mgr = get_time_manager_vaddr();

    f32 step = 0.0f;
    if (!read_guest_f32(mgr + internal::TIME_FRAME_STEP_OFF, step)) {
        return snap;
    }
    snap.frame_step = step;

    f32 period_ms = 1000.0f / internal::TIME_NOMINAL_FPS;
    if (read_guest_f32(mgr + internal::TIME_TARGET_PERIOD_MS_OFF, period_ms)) {
        snap.target_period_ms = period_ms;
    }

    snap.delta_seconds = compute_effective_delta(snap.frame_step, snap.target_period_ms);

    f32 measured_ms = 0.0f;
    if (read_guest_f32(mgr + internal::TIME_MEASURED_MS_OFF, measured_ms)
        && std::isfinite(measured_ms) && measured_ms > 0.0f) {
        snap.measured_ms = measured_ms;
        snap.measured_delta_seconds = measured_ms / 1000.0f;
    } else {
        snap.measured_ms = snap.delta_seconds * 1000.0f;
        snap.measured_delta_seconds = snap.delta_seconds;
    }

    (void)read_guest_u64(mgr + internal::TIME_LAST_TICK_OFF, snap.last_tick);
    (void)read_guest_f32(mgr + internal::TIME_OWED_STEP_OFF, snap.owed_step);
    (void)read_guest_f32(mgr + internal::TIME_ACCUM_MS_OFF, snap.accum_ms);
    (void)read_guest_u32(mgr + internal::TIME_SAMPLE_COUNT_OFF, snap.sample_count);
    (void)read_guest_f32(mgr + internal::TIME_ELAPSED_SECONDS_OFF, snap.elapsed_seconds);
    (void)read_guest_u32(mgr + internal::TIME_MAIN_TICK_COUNT_OFF, snap.main_tick_count);
    (void)read_guest_f32(get_clock_override_vaddr(), snap.clock_override);
    (void)read_guest_u64(get_tick_freq_vaddr(), snap.tick_frequency);

    snap.valid = true;
    return snap;
}

bool read_game_delta_time(f32& out_delta_seconds) noexcept {
    const u64 mgr = get_time_manager_vaddr();
    f32 step = 0.0f;
    if (!read_guest_f32(mgr + internal::TIME_FRAME_STEP_OFF, step)) {
        return false;
    }
    if (!std::isfinite(step) || step < 0.0f) {
        return false;
    }
    f32 period_ms = 1000.0f / internal::TIME_NOMINAL_FPS;
    (void)read_guest_f32(mgr + internal::TIME_TARGET_PERIOD_MS_OFF, period_ms);
    out_delta_seconds = compute_effective_delta(step, period_ms);
    return true;
}

bool read_measured_delta_time(f32& out_delta_seconds) noexcept {
    const u64 mgr = get_time_manager_vaddr();
    f32 measured_ms = 0.0f;
    if (!read_guest_f32(mgr + internal::TIME_MEASURED_MS_OFF, measured_ms)) {
        return false;
    }
    if (!std::isfinite(measured_ms) || measured_ms <= 0.0f) {
        return false;
    }
    out_delta_seconds = measured_ms / 1000.0f;
    return true;
}

bool set_game_clock_override(f32 step_multiplier) noexcept {
    if (!std::isfinite(step_multiplier)) {
        return false;
    }
    return write_guest_f32(get_clock_override_vaddr(), step_multiplier);
}

bool sync_time_state_from_game(TimeState& state) noexcept {
    const GuestTimeSnapshot snap = read_game_time();
    if (!snap.valid) {
        return false;
    }
    state.delta_time = snap.delta_seconds;
    state.unscaled_delta = snap.measured_delta_seconds;
    state.draw_rate = infer_draw_rate(snap.target_period_ms);
    if (snap.main_tick_count > 0) {
        state.frame_count = static_cast<u64>(snap.main_tick_count);
    } else {
        state.frame_count++;
    }
    return true;
}

bool compute_real_time_frame_step(f32 measured_ms, f32 period_ms, f32& out_step) noexcept {
    if (!std::isfinite(measured_ms) || measured_ms <= 0.0f || !std::isfinite(period_ms) || period_ms <= 0.0f) {
        return false;
    }
    f32 step = measured_ms / period_ms;
    if (step < internal::TIME_STEP_MIN) {
        step = internal::TIME_STEP_MIN;
    }
    if (step > internal::TIME_STEP_MAX) {
        step = internal::TIME_STEP_MAX;
    }
    out_step = step;
    return true;
}

bool apply_real_time_frame_step(u64 time_manager_vaddr, bool fallback_to_one) noexcept {
    f32 measured_ms = 0.0f;
    f32 period_ms = 0.0f;
    if (!read_guest_f32(time_manager_vaddr + internal::TIME_MEASURED_MS_OFF, measured_ms) ||
        !read_guest_f32(time_manager_vaddr + internal::TIME_TARGET_PERIOD_MS_OFF, period_ms)) {
        return false;
    }
    f32 step = 1.0f;
    if (!compute_real_time_frame_step(measured_ms, period_ms, step) && !fallback_to_one) {
        return false;
    }
    /* compute_real_time_frame_step still clamps at TIME_STEP_MAX (2.0) because the
     * recorded/replayed route path needs two ticks for a 30 fps scene. On a presented
     * frame, though, two ticks in one frame is a visible jump: cap the real-time path at
     * one console tick. owed_step / accum_ms stay zeroed: the hook is authoritative after
     * orig_frame_clock ran, and preserving the guest accumulator would count the same
     * time twice (or leave a debt that a 1.0 cap could never pay back). */
    if (step > internal::TIME_REAL_STEP_MAX) {
        step = internal::TIME_REAL_STEP_MAX;
    }
    return write_guest_f32(time_manager_vaddr + internal::TIME_FRAME_STEP_OFF, step) &&
           write_guest_f32(time_manager_vaddr + internal::TIME_OWED_STEP_OFF, 0.0f) &&
           write_guest_f32(time_manager_vaddr + internal::TIME_ACCUM_MS_OFF, 0.0f);
}

f32 next_steady_frame_step(SteadyFrameStep& state, f32 real_step) noexcept {
    f32 step = std::round(real_step * internal::TIME_STEADY_STEP_GRID) / internal::TIME_STEADY_STEP_GRID;
    if (!std::isfinite(step) || step < internal::TIME_STEP_MIN) {
        step = internal::TIME_STEP_MIN;
    }
    if (step > internal::TIME_STEP_MAX) {
        step = internal::TIME_STEP_MAX;
    }
    if (step == state.held) {
        state.run = 0;
        return state.held;
    }
    if (step != state.candidate) {
        state.candidate = step;
        state.run = 0;
    }
    if (++state.run >= internal::TIME_STEADY_STEP_FRAMES) {
        state.held = step;
        state.run = 0;
    }
    return state.held;
}

bool apply_steady_frame_step(u64 time_manager_vaddr, SteadyFrameStep& state) noexcept {
    f32 measured_ms = 0.0f;
    f32 period_ms = 0.0f;
    if (!read_guest_f32(time_manager_vaddr + internal::TIME_MEASURED_MS_OFF, measured_ms) ||
        !read_guest_f32(time_manager_vaddr + internal::TIME_TARGET_PERIOD_MS_OFF, period_ms)) {
        return false;
    }
    f32 real_step = 0.0f;
    f32 step = state.held;
    if (compute_real_time_frame_step(measured_ms, period_ms, real_step)) {
        step = next_steady_frame_step(state, real_step);
    }
    return write_guest_f32(time_manager_vaddr + internal::TIME_FRAME_STEP_OFF, step) &&
           write_guest_f32(time_manager_vaddr + internal::TIME_OWED_STEP_OFF, 0.0f) &&
           write_guest_f32(time_manager_vaddr + internal::TIME_ACCUM_MS_OFF, 0.0f);
}

bool apply_fixed_frame_step(u64 time_manager_vaddr, f32 step) noexcept {
    return write_guest_f32(time_manager_vaddr + internal::TIME_FRAME_STEP_OFF, step) &&
           write_guest_f32(time_manager_vaddr + internal::TIME_OWED_STEP_OFF, 0.0f) &&
           write_guest_f32(time_manager_vaddr + internal::TIME_ACCUM_MS_OFF, 0.0f);
}

bool game_in_30fps_mode(u32 fixed_rate_arg, f32 requested_step) noexcept {
    u32 flags = 0;
    if (read_guest_u32(internal::GUEST_MAIN_MODULE_BASE + internal::TIME_STATE_FLAGS_OFFSET, flags)) {
        return (flags & internal::TIME_STATE_FLAG_30FPS) != 0;
    }
    return fixed_rate_arg == 0 && requested_step >= internal::TIME_STEP_30FPS_THRESHOLD;
}

bool read_game_clock_override(f32& out_value) noexcept {
    return read_guest_f32(get_clock_override_vaddr(), out_value);
}

bool read_time_probe(u64 time_manager_vaddr, f32& out_measured_ms, f32& out_period_ms,
                     f32& out_frame_step, f32& out_clock_override) noexcept {
    if (!read_guest_f32(time_manager_vaddr + internal::TIME_MEASURED_MS_OFF, out_measured_ms) ||
        !read_guest_f32(time_manager_vaddr + internal::TIME_TARGET_PERIOD_MS_OFF, out_period_ms) ||
        !read_guest_f32(time_manager_vaddr + internal::TIME_FRAME_STEP_OFF, out_frame_step)) {
        return false;
    }
    if (!read_guest_f32(get_clock_override_vaddr(), out_clock_override)) {
        out_clock_override = -1.0f;
    }
    return true;
}

} // namespace cereza::sdk
