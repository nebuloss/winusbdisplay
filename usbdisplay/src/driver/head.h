/* SPDX-License-Identifier: GPL-2.0-only
 *
 * One physical adapter and the monitor behind it.
 *
 * Everything that exists once per dongle lives here: the open hardware, the
 * thread that writes to it, the pipeline that feeds it, the monitor Windows
 * sees, its pointer, and the lock over all of them. Nothing is shared
 * between two of these on purpose. A transfer can hold a lock for a hundred
 * milliseconds and unplugging one adapter tears its half of everything
 * down, and neither may be felt on the other screen.
 *
 * The graphics device is per head for a harder reason: each pipeline draws
 * from its own thread, and a Direct3D immediate context may only be used
 * from one at a time.
 *
 * A head is a connector as Windows understands it. It exists whether or not
 * an adapter is plugged into it, and IndirectDevice decides which adapter
 * goes where.
 */

#pragma once

#include <windows.h>

#include <wdf.h>

#include <iddcx.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../core/display_device.h"
#include "cursor.h"
#include "graphics.h"
#include "pipeline.h"
#include "sender.h"

namespace usbdisplay {

class Head {
 public:
  explicit Head(int slot) : slot_(slot) {}
  ~Head();

  /* The display adapter exists, so monitors can be created from here on.
   * Announces one at once if the hardware was found first. */
  void OnAdapterReady(IDDCX_ADAPTER adapter);

  /* Opens an adapter and brings its monitor up. Returns false with the
   * reason in `error` when it cannot be opened. */
  bool Attach(const std::string& identity, std::string* error);

  /* Takes the monitor away and closes the adapter. `why` is logged, and is
   * not decoration: this runs both when the hardware has been unplugged and
   * on an ordinary stop, and a single message covering both claimed the
   * adapter had vanished every time the driver was shut down. That reads in
   * the log exactly like the one fault it is most important to recognise,
   * and it has already sent an investigation the wrong way. */
  void Detach(const char* why);

  /* Which adapter is attached, empty for none. */
  std::string identity();

  /* False only when an adapter is attached and is no longer plugged in. */
  bool StillPresent();

  /* Reprograms the hardware after a sleep. A chip that has been through
   * a USB suspend has lost its mode and will accept transfers while
   * displaying nothing. */
  void WakeHardware();

  /* Applies this monitor's part of a mode change. The operating system
   * commits every monitor at once, so this is also called when it is the
   * other screen that changed. */
  NTSTATUS CommitPath(const IDDCX_PATH& path);

  NTSTATUS AssignSwapChain(const IDARG_IN_SETSWAPCHAIN* args);
  void UnassignSwapChain();

  /* The mode list is read by callbacks on the OS thread while the watcher
   * thread may be rebuilding it after a hot-plug, so it is copied out under
   * the lock rather than handed out by reference. */
  std::vector<Mode> modes();

  /* Applies a gamma table from the operating system. This is how ordinary
   * Windows brightness tools reach this monitor: the paths they normally
   * use need either a graphics card's I2C master or a kernel driver, and an
   * indirect display has neither, but the display stack will hand the gamma
   * table to a driver that declares it applies one. */
  NTSTATUS SetGammaRamp(const IDARG_IN_SET_GAMMARAMP* args);

 private:
  void CreateMonitor();
  void AnnounceMonitor();
  void RemoveMonitor();

  const int slot_;
  IDDCX_ADAPTER adapter_ = nullptr;
  IDDCX_MONITOR monitor_ = nullptr;

  /* Kept for the life of the head rather than of a swapchain: the graphics
   * device is slow to create and the pointer belongs to the monitor, so
   * neither should be rebuilt every time a swapchain is handed over. */
  GraphicsContext graphics_;
  CursorOverlay cursor_;

  std::unique_ptr<DisplayDevice> device_;
  std::unique_ptr<FrameSender> sender_;
  std::unique_ptr<Pipeline> pipeline_;

  /* Guards everything above and below that the watcher thread and the OS
   * callbacks both touch. */
  std::mutex lock_;

  std::string identity_;
  bool pending_arrival_ = false;

  /* The gamma table in force, kept here so it survives a swapchain being
   * torn down and rebuilt, which happens on every mode change. */
  GammaRamp gamma_;

  VideoPort port_ = VideoPort::kUnknown;
  std::vector<uint8_t> edid_;
  bool edid_valid_ = false;
  std::vector<Mode> modes_;
  Mode active_mode_ = {1920, 1080, 60, 0x81};

  /* Whether active_mode_ is what the hardware was last told, as opposed to
   * what it will probably be told. */
  bool programmed_ = false;
};

/* Made up when the panel has no readable EDID, so the monitor still appears
 * and the user has something to work with rather than nothing at all. */
void BuildFallbackEdid(std::vector<uint8_t>* edid, int width, int height,
                       int hz);

/* The mode enumeration callbacks use a two pass convention: called once with
 * no buffer to learn the count, then again to fill it. */
UINT FillMonitorModes(const std::vector<Mode>& modes, UINT capacity,
                      IDDCX_MONITOR_MODE* out,
                      IDDCX_MONITOR_MODE_ORIGIN origin);
UINT FillTargetModes(const std::vector<Mode>& modes, UINT capacity,
                     IDDCX_TARGET_MODE* out);

}  // namespace usbdisplay

/* Creating a monitor with null object attributes succeeds, and then
 * announcing its arrival fails with a status that means nothing at all
 * ("device not ready"). Real attributes with a context type are required.
 *
 * Outside the namespace deliberately: the framework's context macros paste
 * the type name into new identifiers, which a qualified name breaks. */
struct MonitorContextWrapper {
  usbdisplay::Head* head;
};

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(MonitorContextWrapper, GetMonitorContext)
