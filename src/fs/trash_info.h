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

  inline constexpr std::size_t kBoundaryTrashDepth = 3;
  std::vector<Location> boundaryTrashFolders(const CancelToken& token, std::size_t maxDepth = kBoundaryTrashDepth);
  std::vector<Location> boundaryTrashFoldersUnder(const std::filesystem::path& root, std::size_t maxDepth);
} // namespace luciole
