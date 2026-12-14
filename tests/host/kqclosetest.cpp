// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of kqueue teardown (kernel/kevent.cpp): closing a kqueue gives back the
// knotes registered on it. XNU kqueue_close drops every knote of the queue, whatever
// its filter: a user event, a timer, a process or mach port watch has no descriptor of
// its own to close, so a process that opens and closes kqueues must not run out of
// knote slots. Before the fix, a kqueue opened after another one was closed could not
// take a knote once the table had been filled through the closed one.
//   scripts/test-host.sh
#include <ctime>
#include <unistd.h>

#include <cstdint>
#include <cstdio>

#include "../../kernel/kevent.h"
#include "../../kernel/trap.h"

namespace idroid {
char g_exe_path[1024];  // the test replaces kernel/main.cpp
}

namespace {

struct Change {  // struct kevent64_s
  uint64_t ident;
  int16_t filter;
  uint16_t flags;
  uint32_t fflags;
  uint64_t data;
  uint64_t udata;
  uint64_t ext[2];
};

idroid::trap::Ctx g_ctx{nullptr, nullptr};
int g_kq;

// Adds one knote to g_kq; false if the kernel refused it (an EV_ERROR event comes back).
bool add_knote(uint64_t ident) {
  Change change{};
  change.ident = ident;
  change.filter = -10;  // EVFILT_USER: no descriptor, the knote is the registration
  change.flags = 0x1;    // EV_ADD
  Change event{};
  timespec no_wait{0, 0};  // apply the changes, then return: nothing is ready
  uint64_t a[7] = {static_cast<uint64_t>(g_kq), reinterpret_cast<uint64_t>(&change), 1,
                   reinterpret_cast<uint64_t>(&event), 1, 0,
                   reinterpret_cast<uint64_t>(&no_wait)};
  idroid::trap::Sys r = idroid::kevent::kevent(g_ctx, 369 /* kevent64 */, a);
  return r.err == 0 && r.v0 == 0;
}

}  // namespace

int main() {
  idroid::trap::Sys kq = idroid::kevent::kqueue_create();
  if (kq.err) {
    printf("FAIL kqueue_create: errno %d\n", kq.err);
    return 1;
  }
  g_kq = static_cast<int>(kq.v0);

  // Fill the knote table through this one kqueue: the add that finds none fails.
  int n = 0;
  while (n < 100000 && add_knote(static_cast<uint64_t>(n) + 1)) ++n;
  printf("knotes on the first kqueue: %d\n", n);
  if (n == 0 || n >= 100000) {
    printf("FAIL the knote table was not filled\n");
    return 1;
  }

  idroid::kevent::fd_closed(g_kq);
  close(g_kq);

  // Every one of them goes back to the table with the kqueue.
  kq = idroid::kevent::kqueue_create();
  if (kq.err) {
    printf("FAIL second kqueue_create: errno %d\n", kq.err);
    return 1;
  }
  g_kq = static_cast<int>(kq.v0);
  int again = 0;
  while (again < n && add_knote(static_cast<uint64_t>(again) + 1)) ++again;
  if (again != n) {
    printf("FAIL a closed kqueue kept %d of its %d knotes\n", n - again, n);
    return 1;
  }
  printf("kqclosetest: all ok\n");
  return 0;
}
