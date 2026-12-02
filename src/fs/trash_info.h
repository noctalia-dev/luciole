#pragma once

#include "fs/cancel_token.h"
#include "fs/location.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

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

  // Where Luciole staged a .Trash-<uid> folder is remembered here; the Trash view and Empty Trash read
  // this registry instead of scanning mounts.
  void registerTrashRoot(const std::string& pathOrUri);
  std::vector<Location> registeredTrashFolders(const CancelToken& token);
} // namespace luciole
