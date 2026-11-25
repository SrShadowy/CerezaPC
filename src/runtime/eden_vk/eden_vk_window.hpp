// CerezaPC Eden Vulkan Engine — SDL3 Window & Vulkan Surface Abstraction
// Linux First: C++20, zero <windows.h> leakage. Budget: <= 120 lines.

#pragma once

#include <memory>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include "common/frontend/emu_window.h"
#include "common/frontend/graphics_context.h"

namespace Cereza::Eden {

class DummyGraphicsContext final : public Core::Frontend::GraphicsContext {
public:
    void MakeCurrent() override {}
    void DoneCurrent() override {}
};

class EmuWindowSDL3 final : public Core::Frontend::EmuWindow {
public:
    explicit EmuWindowSDL3(SDL_Window* window) : sdl_window{window} {
        SDL_PropertiesID props = SDL_GetWindowProperties(window);

        if (void* wl_surface = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr)) {
            window_info.type = Core::Frontend::WindowSystemType::Wayland;
            window_info.display_connection = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
            window_info.render_surface = wl_surface;
        } else if (void* x11_display = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr)) {
            window_info.type = Core::Frontend::WindowSystemType::X11;
            window_info.display_connection = x11_display;
            window_info.render_surface = reinterpret_cast<void*>(
                static_cast<uintptr_t>(SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0)));
        } else {
            window_info.type = Core::Frontend::WindowSystemType::Headless;
            window_info.render_surface = nullptr;
        }

        int w = 1280, h = 720;
        SDL_GetWindowSize(window, &w, &h);
        UpdateCurrentFramebufferLayout(w, h);
    }

    ~EmuWindowSDL3() override = default;

    std::unique_ptr<Core::Frontend::GraphicsContext> CreateSharedContext() const override {
        return std::make_unique<DummyGraphicsContext>();
    }

    void OnMinimalClientAreaChangeRequest(std::pair<u32, u32>) override {}
    bool IsShown() const override { return sdl_window != nullptr; }

    SDL_Window* GetSDLWindow() const { return sdl_window; }

private:
    SDL_Window* sdl_window{nullptr};
};

} // namespace Cereza::Eden
