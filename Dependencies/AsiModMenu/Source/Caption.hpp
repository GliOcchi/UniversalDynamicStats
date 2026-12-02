#pragma once

#include <array>
#include <cstdint>
#include <memory>

namespace asi_menu::caption {
inline constexpr int width = 720;
inline constexpr int height = 104;

struct Pixels {
    // Top-down, straight-alpha BGRA, suitable for DXGI_FORMAT_B8G8R8A8_UNORM.
    std::array<std::uint8_t, width * height * 4> bytes{};
    std::uint64_t revision{};
};

// Copies bounded UTF-16 without invoking GDI. Null or empty input clears the line.
void submit(const wchar_t* text, std::uint32_t length, std::uint32_t milliseconds) noexcept;
[[nodiscard]] bool pending() noexcept;

// Called on the menu worker. New text is rasterized once per submission.
void prepare() noexcept;
// Called on the presentation thread. Expired or replaced pixels are never returned.
[[nodiscard]] std::shared_ptr<const Pixels> frame() noexcept;
}
