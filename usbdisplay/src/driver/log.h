/* SPDX-License-Identifier: GPL-2.0-only
 *
 * A file log, because the alternatives do not work here.
 *
 * WDF collapses almost every initialisation failure into one generic status,
 * so the system event log will tell you "problem code 10" and nothing else.
 * A UMDF driver cannot print to a console and attaching a debugger to
 * WUDFHost is not something to do casually. This writes the exact NTSTATUS of
 * every framework call to a file instead, and it is the first thing to read
 * when the device will not start.
 *
 *     C:\Windows\Temp\usbdisplaydd.log
 */

#pragma once

namespace usbdisplay {

void LogReset();
void Log(const char* format, ...);

/* Marks every line this thread writes, for as long as this exists, with the
 * connector it is about. Two adapters run the same code at the same time,
 * and without this their lines are indistinguishable. A thread started
 * inside one does not inherit it, so it has to be handed CurrentLogSlot(). */
class LogSlotScope {
 public:
  explicit LogSlotScope(int slot);
  ~LogSlotScope();
  LogSlotScope(const LogSlotScope&) = delete;
  LogSlotScope& operator=(const LogSlotScope&) = delete;

 private:
  int previous_;
};

/* Negative when the thread is not working for any one connector. */
int CurrentLogSlot();

}  // namespace usbdisplay
