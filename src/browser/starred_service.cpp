#include "browser/starred_service.h"

#include "config/state_store.h"
#include "fs/background_job.h"

#include <algorithm>
#include <stdexcept>

namespace {
  struct Reply {
    std::shared_ptr<const luciole::DirectoryModel::StarredUris> uris;
    std::string warning;
  };

  void requireLoaded(luciole::StateStore& store) {
    if (!store.load()) {
      throw std::runtime_error(store.issues().front().format());
    }
  }

  Reply result(const luciole::StateStore& store) {
    auto uris = std::make_shared<luciole::DirectoryModel::StarredUris>();
    for (const auto& uri : store.state().starredUris) {
      uris->insert(luciole::Location::fromUri(uri).uri());
    }
    return {std::move(uris), store.issues().empty() ? std::string{} : store.issues().front().format()};
  }
} // namespace

struct luciole::StarredService::State {
  std::filesystem::path path;
  std::shared_ptr<const DirectoryModel::StarredUris> uris = std::make_shared<const DirectoryModel::StarredUris>();
  std::function<void(const std::string&)> changed;
  bool active = true, busy = true, ready = false;

  void complete(JobResult<Reply> reply) {
    busy = false;
    if (!active) {
      return;
    }
    if (reply) {
      uris = std::move(reply->uris);
      ready = true;
    }
    if (changed) {
      changed(reply ? reply->warning : reply.error().message);
    }
  }
};

luciole::StarredService::StarredService(std::filesystem::path path) : m_state(std::make_shared<State>()) {
  m_state->path = std::move(path);
  runJob<Reply>(
      [path = m_state->path] {
        StateStore store(path);
        requireLoaded(store);
        return result(store);
      },
      [state = m_state](JobResult<Reply> reply) { state->complete(std::move(reply)); }
  );
}

luciole::StarredService::~StarredService() {
  m_state->active = false;
  m_state->changed = {};
}
bool luciole::StarredService::busy() const { return m_state->busy; }
bool luciole::StarredService::ready() const { return m_state->ready; }
bool luciole::StarredService::isStarred(const Location& location) const {
  return m_state->uris->contains(location.uri());
}
std::shared_ptr<const luciole::DirectoryModel::StarredUris> luciole::StarredService::snapshot() const {
  return m_state->uris;
}
void luciole::StarredService::setChangedCallback(std::function<void(const std::string&)> callback) {
  m_state->changed = std::move(callback);
}

void luciole::StarredService::setStarred(const std::vector<Location>& folders, bool starred) {
  if (busy() || !ready() || folders.empty()) {
    return;
  }
  m_state->busy = true;
  runJob<Reply>(
      [path = m_state->path, folders, starred] {
        StateStore store(path);
        requireLoaded(store);
        auto uris = *result(store).uris;
        for (const auto& folder : folders) {
          if (starred) {
            uris.insert(folder.uri());
          } else {
            uris.erase(folder.uri());
          }
        }
        std::vector<std::string> saved(uris.begin(), uris.end());
        std::ranges::sort(saved);
        if (store.saveStarred(std::move(saved)) == AtomicWriteState::NotCommitted) {
          throw std::runtime_error(store.issues().front().format());
        }
        return result(store);
      },
      [state = m_state](JobResult<Reply> reply) { state->complete(std::move(reply)); }
  );
}
