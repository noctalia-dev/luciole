#include "test_check.h"
#include "ui/browser/sidebar_sections.h"

#include <array>

int main() {
  using namespace luciole;
  const auto home = Location::fromPath("/home/test");
  const auto publicFolder = Location::fromPath("/home/test/Public");
  const auto pinned = Location::fromPath("/home/test/Proposal");
  const auto disk = Location::fromPath("/media/test/extSSD");
  const std::array places{
      UserPlace{{.label = "Home", .location = home, .iconName = {}}, "home"},
      UserPlace{{.label = "Public", .location = publicFolder, .iconName = {}}, "users"},
  };
  const std::array drives{
      Drive{.key = "disk", .label = "extSSD", .glyph = "device-sd-card", .root = disk, .usage = {}, .iconName = {}},
  };
  TEST_CHECK(sidebarSection(pinned, places, drives) == SidebarSection::Pinned);
  TEST_CHECK(sidebarSection(home, places, drives) == SidebarSection::Folders);
  TEST_CHECK(sidebarSection(publicFolder, places, drives) == SidebarSection::Other);
  TEST_CHECK(sidebarSection(disk, places, drives) == SidebarSection::Other);
  TEST_CHECK(sidebarSection(Location::fromPath("/"), places, {}) == SidebarSection::Other);
  TEST_CHECK(sidebarSection(Location::network(), places, {}) == SidebarSection::Other);
  TEST_CHECK(sidebarSection(Location::recent(), places, {}) == SidebarSection::Other);
  TEST_CHECK(sidebarSection(Location::trash(), places, {}) == SidebarSection::Other);
  TEST_CHECK(sidebarSection(pinned, {}, {}) == SidebarSection::Pinned);
}
