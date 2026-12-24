/* SPDX-License-Identifier: GPL-2.0-only
 *
 * What the driver and the brightness control have to agree on about a
 * connector: the identity its monitor carries, and where its brightness is
 * kept.
 *
 * The identity is how a program that sees only Windows' view of a monitor
 * works out which connector it is on. Two identical panels are otherwise
 * indistinguishable, since each reports the panel's own name.
 */

#pragma once

#include <windows.h>

#include <string>

#include "slots.h"

namespace usbdisplay {

// {8E4D9A41-6B3C-4F27-9E52-D1A70C8B5F36}, last byte plus the connector
inline GUID MonitorIdentity(int slot) {
  GUID identity = {0x8e4d9a41,
                   0x6b3c,
                   0x4f27,
                   {0x9e, 0x52, 0xd1, 0xa7, 0x0c, 0x8b, 0x5f, 0x36}};
  identity.Data4[7] = static_cast<unsigned char>(identity.Data4[7] + slot);
  return identity;
}

/* The connector that identity belongs to, or -1 if it is not one of ours. */
inline int SlotFromMonitorIdentity(const GUID& identity) {
  for (int slot = 0; slot < static_cast<int>(kMaxAdapters); ++slot) {
    if (IsEqualGUID(identity, MonitorIdentity(slot))) {
      return slot;
    }
  }
  return -1;
}

/* The setting every screen follows until it has been given one of its own,
 * which is also the only one there was when there could be only one screen. */
constexpr wchar_t kSharedBrightness[] = L"Brightness";

/* The setting for one screen, or the shared one for a negative slot. */
inline std::wstring BrightnessValueName(int slot) {
  return slot < 0 ? std::wstring(kSharedBrightness)
                  : kSharedBrightness + std::to_wstring(slot);
}

}  // namespace usbdisplay
