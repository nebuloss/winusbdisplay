/* SPDX-License-Identifier: GPL-2.0-only */

#include "device.h"

#include <algorithm>
#include <vector>

#include "log.h"
#include "settings.h"

namespace usbdisplay {

/* How often to look for adapters.
 *
 * Nothing notifies a root enumerated device that USB hardware has come or
 * gone, so this polls. Once a second is far below what a person notices when
 * plugging something in, and the check itself is a cheap enumeration that
 * touches no hardware when there is none. */
constexpr unsigned kWatchIntervalMs = 1000;

IndirectDevice::IndirectDevice(WDFDEVICE wdf_device) : wdf_device_(wdf_device) {
  for (size_t i = 0; i < kMaxAdapters; ++i) {
    heads_[i].reset(new Head(static_cast<int>(i)));
    remembered_[i] = ReadRememberedAdapter(static_cast<int>(i));
  }
}

NTSTATUS IndirectDevice::PrepareHardware() {
  /* Deliberately succeeds whether or not an adapter is plugged in.
   *
   * Failing here would be the obvious thing and it is wrong: the device node
   * is created once, at install time, and never restarted, so a driver that
   * refuses to start without hardware present stays broken for good. The
   * user plugs the adapter in, nothing happens, and the only way out is to
   * reinstall. Starting regardless and watching for the hardware is what
   * makes plugging it in work. */
  watcher_stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (!watcher_stop_) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }

  Scan();
  watcher_ = std::thread(&IndirectDevice::WatcherLoop, this);
  return STATUS_SUCCESS;
}

void IndirectDevice::Scan() {
  for (auto& head : heads_) {
    if (!head->StillPresent()) {
      head->Detach("the adapter is gone");
    }
  }

  AdapterSlot slots[kMaxAdapters];
  std::vector<std::string> attached;
  for (size_t i = 0; i < kMaxAdapters; ++i) {
    const std::string identity = heads_[i]->identity();
    slots[i].remembered = remembered_[i];
    slots[i].occupied = !identity.empty();
    if (slots[i].occupied) {
      attached.push_back(identity);
    }
  }

  const std::vector<std::string> present = ListDisplayDevices();
  for (const std::string& identity : present) {
    if (std::find(attached.begin(), attached.end(), identity) !=
        attached.end()) {
      continue;
    }

    std::string error;
    const int slot = ChooseSlot(slots, identity);
    if (slot < 0) {
      error = "every connector is in use";
    } else if (heads_[slot]->Attach(identity, &error)) {
      slots[slot].occupied = true;
      attach_errors_.erase(identity);
      if (remembered_[slot] != identity) {
        remembered_[slot] = identity;
        if (!RememberAdapter(slot, identity)) {
          Log("attach: could not record which adapter is on connector %d, so "
              "screens may change places after a restart",
              slot);
        }
      }
      continue;
    }

    /* Ordinary, since the console tool may be holding it. Logged only when
     * the reason changes, so that sitting like this for hours does not fill
     * the log with the same line. */
    std::string& last = attach_errors_[identity];
    if (last != error) {
      last = error;
      Log("attach: waiting for %s (%s)", identity.c_str(), error.c_str());
    }
  }

  if (present.empty() && attached.empty()) {
    if (!reported_waiting_) {
      reported_waiting_ = true;
      Log("attach: no adapter plugged in, watching for one");
    }
  } else {
    reported_waiting_ = false;
  }
}

void IndirectDevice::WatcherLoop() {
  while (WaitForSingleObject(watcher_stop_, kWatchIntervalMs) !=
         WAIT_OBJECT_0) {
    Scan();
  }
}

void IndirectDevice::ReleaseHardware() {
  const ULONGLONG started = GetTickCount64();
  Log("ReleaseHardware: stopping");

  if (watcher_stop_) {
    SetEvent(watcher_stop_);
  }
  if (watcher_.joinable()) {
    watcher_.join();
  }

  for (auto& head : heads_) {
    head->Detach("the driver is stopping");
  }

  if (watcher_stop_) {
    CloseHandle(watcher_stop_);
    watcher_stop_ = nullptr;
  }
  Log("ReleaseHardware: done in %llu ms", GetTickCount64() - started);
}

void IndirectDevice::OnAdapterReady(IDDCX_ADAPTER adapter) {
  {
    std::lock_guard<std::mutex> guard(lock_);
    adapter_ = adapter;
  }
  for (auto& head : heads_) {
    head->OnAdapterReady(adapter);
  }
}

bool IndirectDevice::AdapterCreated() const {
  std::lock_guard<std::mutex> guard(lock_);
  return adapter_ != nullptr;
}

void IndirectDevice::WakeHardware() {
  for (auto& head : heads_) {
    head->WakeHardware();
  }
}

NTSTATUS IndirectDevice::CommitModes(const IDARG_IN_COMMITMODES* args) {
  /* Every path is applied even when one fails, so that trouble with one
   * adapter does not leave the other on a mode Windows believes changed. */
  NTSTATUS result = STATUS_SUCCESS;
  for (UINT i = 0; i < args->PathCount; ++i) {
    const IDDCX_PATH& path = args->pPaths[i];
    auto* wrapper = GetMonitorContext(path.MonitorObject);
    if (!wrapper || !wrapper->head) {
      continue;
    }
    const NTSTATUS status = wrapper->head->CommitPath(path);
    if (!NT_SUCCESS(status) && NT_SUCCESS(result)) {
      result = status;
    }
  }
  return result;
}

}  // namespace usbdisplay
