/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The display adapter Windows sees, and which dongle is on which connector.
 *
 * One of these exists however many dongles are plugged in. Each dongle gets
 * a Head, which holds everything that is its own; what is left here is
 * finding them, giving each a connector, and noticing when one goes.
 *
 * ## Why this driver is not attached to the USB device
 *
 * It would be natural to bind this to the adapter's display interface and
 * talk to it through the framework's USB support. That does not start. The
 * indirect display stack requires an upper filter that turns out to be
 * incompatible with the framework's WinUSB dispatcher, and neither of
 * Windows' own indirect display drivers declares one either.
 *
 * So this is a root enumerated software device that reaches the hardware
 * through ordinary user mode handles, which works because these drivers run
 * in a user mode host process. The consequence is that two packages have to
 * be installed: this one, and the one that binds WinUSB to the display
 * interface.
 *
 * It also means **nothing tells this driver when the adapter is plugged in
 * or pulled out**. A root enumerated node is not a child of the USB device,
 * so PnP has no reason to start or stop it when the hardware comes and goes.
 * Without something to bridge that gap, unplugging the adapter leaves a
 * phantom monitor in Windows holding the user's windows and showing a frozen
 * desktop, and plugging it back in does nothing at all. That is what the
 * watcher thread below is for: it looks for the hardware, brings the monitor
 * up when it appears, and takes it away when it goes.
 */

#pragma once

#include <windows.h>

#include <wdf.h>

#include <iddcx.h>

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "../core/slots.h"
#include "head.h"

namespace usbdisplay {

class IndirectDevice {
 public:
  explicit IndirectDevice(WDFDEVICE wdf_device);

  NTSTATUS PrepareHardware();
  void ReleaseHardware();

  void OnAdapterReady(IDDCX_ADAPTER adapter);

  /* Whether the adapter object exists, which distinguishes starting up
   * from waking: the framework powers the device up both times and the
   * adapter may only be created once. */
  bool AdapterCreated() const;

  void WakeHardware();
  NTSTATUS CommitModes(const IDARG_IN_COMMITMODES* args);

 private:
  /* One pass of looking for hardware: lets go of adapters that have been
   * unplugged and attaches any that are new. Only ever run from one thread
   * at a time, so what it alone uses needs no lock. */
  void Scan();
  void WatcherLoop();

  /* Kept although nothing reads it: it is the handle this object belongs
   * to, and the first thing anyone adding a framework call here will need.
   * Named in the constructor so the ownership is plain. */
  WDFDEVICE wdf_device_;

  mutable std::mutex lock_; /* guards adapter_ */
  IDDCX_ADAPTER adapter_ = nullptr;

  std::unique_ptr<Head> heads_[kMaxAdapters];

  std::thread watcher_;
  HANDLE watcher_stop_ = nullptr;

  /* Used only by Scan. */
  std::string remembered_[kMaxAdapters];
  std::map<std::string, std::string> attach_errors_;
  bool reported_waiting_ = false;
};

}  // namespace usbdisplay

/* Outside the namespace deliberately: the framework's context macros paste
 * the type name into new identifiers, which a qualified name breaks. */
struct DeviceContextWrapper {
  usbdisplay::IndirectDevice* device;

  void Cleanup() {
    delete device;
    device = nullptr;
  }
};

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DeviceContextWrapper, GetDeviceContext)
