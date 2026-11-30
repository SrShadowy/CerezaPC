#pragma once

namespace cereza::sdk {

// Telemetria key=value consumida pela pagina "Infos" do launcher (launcher/ui/tabs/infos.py).
// Implementacao em src/sdk/infos_export.cpp; entry points C em SDK/cereza_sdk_c.h.
[[nodiscard]] bool write_infos(const char* path) noexcept;
void infos_tick() noexcept;

} // namespace cereza::sdk
