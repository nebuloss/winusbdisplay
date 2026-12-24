/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Which of the display's connectors an adapter gets.
 *
 * Windows ties everything a user arranges, position, scaling and which
 * screen is which, to the connector a monitor arrived on, and requires that
 * a connector's number not change across a restart. Handing connectors out
 * in the order adapters happen to be found breaks that as soon as there are
 * two: measured here, one adapter was ready at boot before the other and
 * won, while a restart by hand found them the other way round. The two
 * screens would swap places depending on how the driver was started.
 *
 * So each connector remembers the adapter last seen on it. This is only the
 * decision; keeping the memory is the caller's business.
 */

#pragma once

#include <stddef.h>

#include <string>

namespace usbdisplay {

/* How many adapters can be driven at once. Each costs a monitor Windows has
 * to be told about in advance, and nothing else until it is plugged in. */
constexpr size_t kMaxAdapters = 4;

struct AdapterSlot {
  std::string remembered; /* identity last seen here, empty if none */
  bool occupied = false;
};

/* The slot for `identity`, or -1 when every one is taken. Its own slot if
 * that is free, then one nobody has a claim to, and only then somebody
 * else's: an adapter that is merely unplugged should find its place kept
 * for as long as there is room to keep it. */
inline int ChooseSlot(const AdapterSlot (&slots)[kMaxAdapters],
                      const std::string& identity) {
  int unclaimed = -1;
  int any = -1;
  for (size_t i = 0; i < kMaxAdapters; ++i) {
    if (slots[i].occupied) {
      continue;
    }
    if (slots[i].remembered == identity) {
      return static_cast<int>(i);
    }
    if (unclaimed < 0 && slots[i].remembered.empty()) {
      unclaimed = static_cast<int>(i);
    }
    if (any < 0) {
      any = static_cast<int>(i);
    }
  }
  return unclaimed >= 0 ? unclaimed : any;
}

}  // namespace usbdisplay
