#pragma once

#include "render/core/color.h"
#include "ui/palette.h"

#include <string_view>

namespace luciole {
  inline ColorSpec sidebarGlyphColor(std::string_view glyph, bool selected, bool drive = false) {
    if (selected) {
      return colorSpecFromRole(ColorRole::OnPrimary);
    }
    Color color = hex("#4c8ed9");
    if (drive) {
      color = hex("#63e6e2");
    } else if (glyph == "file-text" || glyph == "file-plus") {
      color = hex("#5e9ed6");
    } else if (glyph == "device-desktop") {
      color = hex("#6e6cd8");
    } else if (glyph == "download") {
      color = hex("#30d158");
    } else if (glyph == "music") {
      color = hex("#ff375f");
    } else if (glyph == "photo") {
      color = hex("#bf5af2");
    } else if (glyph == "video") {
      color = hex("#ff9f0a");
    } else if (glyph == "users") {
      color = hex("#40c8e0");
    } else if (glyph == "clock" || glyph == "history" || glyph == "world" || glyph == "network") {
      color = hex("#64d2ff");
    } else if (glyph == "trash" || glyph == "trash-filled") {
      color = hex("#ff453a");
    }
    return ColorSpec{.role = std::nullopt, .fixed = color};
  }
} // namespace luciole
