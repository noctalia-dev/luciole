#pragma once

#include "browser/directory_model.h"

#include <filesystem>
#include <functional>
#include <memory>

namespace luciole {
  class StarredService {
  public:
    explicit StarredService(std::filesystem::path path);
    ~StarredService();
    StarredService(const StarredService&) = delete;
    StarredService& operator=(const StarredService&) = delete;
    bool busy() const;
    bool ready() const;
    bool isStarred(const Location& location) const;
    std::shared_ptr<const DirectoryModel::StarredUris> snapshot() const;
    void setStarred(const std::vector<Location>& folders, bool starred);
    void setChangedCallback(std::function<void(const std::string&)> callback);

  private:
    struct State;
    std::shared_ptr<State> m_state;
  };
} // namespace luciole
