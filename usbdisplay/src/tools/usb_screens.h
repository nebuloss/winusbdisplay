/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Whether every USB screen that is plugged in is part of the desktop.
 *
 * Shared by the installer step and the tray program, which both extend the
 * desktop onto a screen Windows announced and then left out. Asking about
 * "the" display stopped being enough with two adapters: the one already on
 * the desktop answered for the one that was not.
 *
 * Asked of the display configuration rather than the device list, because
 * the list has an entry for every connector the driver offers whether or not
 * anything is on it, and an empty connector looks just like a missing
 * screen.
 */

#pragma once

#include <windows.h>

#include <vector>

namespace usbdisplay {

struct UsbScreens {
  int present = 0;    /* plugged in */
  int on_desktop = 0; /* and showing part of the desktop */
};

/* `adapter_match` is text the adapter's own description contains. */
inline UsbScreens CountUsbScreens(const wchar_t* adapter_match) {
  UsbScreens result;

  UINT32 path_count = 0;
  UINT32 mode_count = 0;
  std::vector<DISPLAYCONFIG_PATH_INFO> paths;
  std::vector<DISPLAYCONFIG_MODE_INFO> modes;
  LONG status = ERROR_INSUFFICIENT_BUFFER;
  /* The answer can grow between asking its size and asking for it. */
  for (int attempt = 0; attempt < 3 && status == ERROR_INSUFFICIENT_BUFFER;
       ++attempt) {
    if (GetDisplayConfigBufferSizes(QDC_ALL_PATHS, &path_count, &mode_count) !=
        ERROR_SUCCESS) {
      return result;
    }
    paths.resize(path_count);
    modes.resize(mode_count);
    status = QueryDisplayConfig(QDC_ALL_PATHS, &path_count, paths.data(),
                                &mode_count, modes.data(), nullptr);
  }
  if (status != ERROR_SUCCESS) {
    return result;
  }
  paths.resize(path_count);

  struct Target {
    LUID adapter;
    UINT32 id;
    bool active;
  };
  std::vector<Target> targets;

  for (const DISPLAYCONFIG_PATH_INFO& path : paths) {
    if (!path.targetInfo.targetAvailable) {
      continue;
    }

    DISPLAYCONFIG_SOURCE_DEVICE_NAME source = {};
    source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
    source.header.size = sizeof(source);
    source.header.adapterId = path.sourceInfo.adapterId;
    source.header.id = path.sourceInfo.id;
    if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) {
      continue;
    }

    bool ours = false;
    for (DWORD i = 0;; ++i) {
      DISPLAY_DEVICEW device = {};
      device.cb = sizeof(device);
      if (!EnumDisplayDevicesW(nullptr, i, &device, 0)) {
        break;
      }
      if (wcscmp(device.DeviceName, source.viewGdiDeviceName) == 0) {
        ours = wcsstr(device.DeviceString, adapter_match) != nullptr;
        break;
      }
    }
    if (!ours) {
      continue;
    }

    /* A screen appears once for each part of the desktop it could show, and
     * at most one of those is active. */
    const bool active = (path.flags & DISPLAYCONFIG_PATH_ACTIVE) != 0;
    bool known = false;
    for (Target& target : targets) {
      if (target.id == path.targetInfo.id &&
          target.adapter.LowPart == path.targetInfo.adapterId.LowPart &&
          target.adapter.HighPart == path.targetInfo.adapterId.HighPart) {
        target.active = target.active || active;
        known = true;
        break;
      }
    }
    if (!known) {
      targets.push_back({path.targetInfo.adapterId, path.targetInfo.id, active});
    }
  }

  for (const Target& target : targets) {
    ++result.present;
    result.on_desktop += target.active ? 1 : 0;
  }
  return result;
}

}  // namespace usbdisplay
