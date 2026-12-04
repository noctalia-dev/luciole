#pragma once

#include "browser/places.h"
#include "fs/drive_monitor.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace luciole {
  enum class SidebarSection : std::uint8_t { Pinned, Folders, Other };
  inline constexpr std::array kSidebarSections{SidebarSection::Pinned, SidebarSection::Folders, SidebarSection::Other};

  inline SidebarSection sidebarSection(
      const Location& location, std::span<const UserPlace> places, std::span<const Drive> drives
  ) {
    if (location.isTrash() || location == Location::recent() || location == Location::network()
        || location == Location::fromPath("/")
        || std::ranges::any_of(drives, [&](const Drive& drive) {
             return drive.root == location || drive.activation == location;
           })) {
      return SidebarSection::Other;
    }
    const auto known = std::ranges::find_if(places, [&](const UserPlace& place) {
      return place.bookmark.location == location;
    });
    if (known == places.end()) {
      return SidebarSection::Pinned;
    }
    return known->glyphName == "users" ? SidebarSection::Other : SidebarSection::Folders;
  }
} // namespace luciole
