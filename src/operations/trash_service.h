#pragma once

#include "fs/cancel_token.h"
#include "fs/file_error.h"
#include "fs/location.h"
#include "operations/transfer_service.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace luciole {
  enum class TrashStatus { Idle, Preparing, Ready, Trashing, Finished, Error, Cancelled };
  enum class TrashOutcome { Trashed, Deleted, Failed, Cancelled };
  void stageRemoteItemIntoTrash(
      const Location& source, const std::string& name, const Location& ancestor, const std::string& original,
      const CancelToken& token
  );
  void trashRemoteItemViaFallback(const Location& source, const CancelToken& token);
  struct TrashResult {
    Location source;
    TrashOutcome outcome = TrashOutcome::Cancelled;
    std::optional<FileError> error;
  };
  struct TrashSnapshot {
    TrashStatus status = TrashStatus::Idle;
    std::vector<TrashResult> results;
    std::optional<FileError> error;
  };

  // Preparation pins native entries and their containing folders before any move.
  class TrashService {
  public:
    TrashService();
    ~TrashService();
    TrashService(const TrashService&) = delete;
    TrashService& operator=(const TrashService&) = delete;
    bool prepare(const Location& parent, std::vector<Location> sources);
    // Native drag payloads can span containing folders; preparation pins each one before any move.
    bool prepare(std::vector<Location> sources);
    bool trash();
    void cancel();
    bool busy() const;
    bool canTrash() const;
    std::size_t completed() const;
    const TrashSnapshot& snapshot() const;
    // Set when staging into a .Trash-uid folder failed: the page offers permanent deletion.
    std::optional<TransferConflict> conflict() const;
    bool resolve(std::uint64_t id, TransferConflictChoice choice);
    void setChangedCallback(std::function<void()> callback);

  private:
    bool prepareSources(const std::optional<Location>& parent, std::vector<Location> sources);
    struct State;
    std::shared_ptr<State> m_state;
  };
} // namespace luciole
