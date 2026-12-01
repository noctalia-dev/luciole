#pragma once

#include "fs/location.h"

#include <filesystem>
#include <optional>
#include <string>

namespace luciole {
  struct TrashInfo {
    std::optional<Location> original;
    std::optional<std::string> deletionDate;
  };
  std::string trashOriginalParentText(const TrashInfo& info);

  struct PhysicalTrashFolders {
    Location infoDir;
    Location trashDir;
  };
  std::optional<PhysicalTrashFolders> physicalTrashFolders(const Location& folder);
  bool isPhysicalTrashItem(const Location& location);
  std::optional<TrashInfo> readPhysicalTrashInfo(const PhysicalTrashFolders& folders, const std::string& name);
  void removePhysicalTrashInfo(const Location& source);
} // namespace luciole
