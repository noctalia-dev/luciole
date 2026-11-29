#pragma once

#include "model/job_activity.h"

class OperationJob;
namespace luciole {
  struct TransferProgress;
}

// Main-thread snapshots of service facts only. Never performs filesystem I/O or provider queries.
std::optional<luciole::JobActivity> jobActivity(const OperationJob& job, bool details = false);
// The row line of a running transfer: bytes, speed, files and time left, then the current item.
// A paused job shows "Paused" where the speed would be, since it has no speed or time left.
std::string transferMetersText(const luciole::TransferProgress& measured, bool paused = false);
