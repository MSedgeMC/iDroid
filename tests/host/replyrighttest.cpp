// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of a kernel-object request's reply right (kernel/ipc.cpp): the right in the
// message header is taken from the sender at the send, as XNU's ipc_kmsg_copyin does,
// held by the kernel through MIG dispatch, and used for the reply or released when the
// service sends none. A send-once right is therefore used once, and a second request
// cannot send with it again.
//   scripts/test-host.sh
#include <pthread.h>
#include <unistd.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../../kernel/commpage.h"
#include "../../kernel/ipc.h"
#include "../../kernel/memobj.h"
#include "../../kernel/mig.h"
#include "../../kernel/proc.h"
#include "../../kernel/shm.h"
#include "../../kernel/trap.h"

namespace idroid {
uint32_t g_log_mask = 0;
void logf(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc(10, stderr);
}
[[noreturn]] void fatal(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc(10, stderr);
  abort();
}

// What kernel/ipc.cpp uses from the rest of ikernel; this test links it with shm.cpp only.
int create_host_thread(pthread_t* t, const pthread_attr_t* attr, void* (*fn)(void*), void* arg) {
  return pthread_create(t, attr, fn, arg);
}
static std::atomic<uint64_t> g_test_abs_time{0};
namespace commpage {
uint64_t absolute_time() { return g_test_abs_time.load(std::memory_order_acquire); }
}
namespace memobj {
void note_region(uint64_t, uint64_t) {}
void port_gone(uint64_t) {}
void task_gone(int) {}
}  // namespace memobj
namespace vm {
int map_anon(uint64_t* addr, uint64_t size, uint64_t, uint32_t, int) {
  void* p = calloc(1, size ? size : 1);
  if (!p) return 12;  // ENOMEM
  *addr = reinterpret_cast<uint64_t>(p);
  return 0;
}
int deallocate(uint64_t addr, uint64_t size) {
  (void)size;
  free(reinterpret_cast<void*>(addr));
  return 0;
}
}  // namespace vm
namespace proc {
Cred g_cred{};
Cred& cred() { return g_cred; }
int32_t asid() { return 100000; }
}  // namespace proc
namespace trap {
int32_t audit_auid_of(int32_t) { return -1; }
}  // namespace trap
namespace gpu {
void event_port_gone(uint64_t) {}
}
namespace fileport {
void collect() {}
void port_gone(uint64_t) {}
}
namespace iosurface {
void port_gone(uint32_t) {}
}
namespace mig {
// The request is served by this test: a kernel object with data 7 is answered, one with
// data 8 is not. While serving, it looks at the reply right the test watches: the kernel
// must have taken it out of the sender's name space by then.
uint32_t g_watch_name, g_watch_right = 2;
int g_refs_during = -1;
bool parse(Request&) { return true; }
uint64_t serve(trap::Ctx&, Kobj, const Request& rq, uint8_t* out, uint32_t cap, uint32_t* out_size,
               uint64_t* reply_notifier) {
  *out_size = 0;
  *reply_notifier = 0;
  if (g_watch_name) {
    uint32_t refs = 99;
    g_refs_during = ipc::port_get_refs(ipc::current_task(), g_watch_name, g_watch_right, &refs) == 0
                        ? static_cast<int>(refs)
                        : -2;
  }
  if (rq.kobj_data == 7 && cap >= 24) {
    uint32_t header[6] = {0, 24, 0, 0, 0, rq.id + 100};
    memcpy(out, header, sizeof header);
    *out_size = 24;
  }
  return 0;
}
}  // namespace mig
}  // namespace idroid

using namespace idroid;

static int failures;

static void check(bool ok, const char* what) {
  if (!ok) {
    fprintf(stderr, "FAIL %s\n", what);
    ++failures;
  } else {
    printf("ok %s\n", what);
  }
}

// Fills a 24-byte message header for a kernel-object request with a MOVE_SEND_ONCE reply right.
static void request(uint8_t msg[24], uint32_t remote, uint32_t local, uint32_t id) {
  uint32_t bits = 18u << 8;  // local: MOVE_SEND_ONCE
  uint32_t size = 24;
  memset(msg, 0, 24);
  memcpy(msg, &bits, 4);
  memcpy(msg + 4, &size, 4);
  memcpy(msg + 8, &remote, 4);
  memcpy(msg + 12, &local, 4);
  memcpy(msg + 20, &id, 4);
}

static uint64_t send(ipc::MsgArgs& a, uint8_t msg[24], uint32_t remote, uint32_t local, uint32_t id) {
  request(msg, remote, local, id);
  a.options = 1;
  a.bits = 18u << 8;
  a.send_size = 24;
  a.remote = remote;
  a.local = local;
  a.id = id;
  a.buf = reinterpret_cast<uint64_t>(msg);
  trap::Ctx ctx{};
  return ipc::mach_msg(ctx, a);
}

int main() {
  shm::init();
  ipc::init(static_cast<int32_t>(getpid()));

  // No reply: the send-once right is used by the send and ends with the request.
  uint32_t port = ipc::port_allocate(1);
  check(ipc::port_insert_right(port, port, 21) == 0, "a send-once reply right is made");
  const uint32_t kobj = ipc::io_object_port(8);
  uint8_t msg[24];
  ipc::MsgArgs a{};
  mig::g_watch_name = port;
  mig::g_refs_during = -1;
  check(send(a, msg, kobj, port, 0x5151) == ipc::MACH_MSG_SUCCESS,
        "a kernel object request with a send-once reply right");
  check(mig::g_refs_during == 0, "the reply right is out of the sender while the request is served");
  uint32_t refs = 1;
  check(ipc::port_get_refs(ipc::current_task(), port, 2, &refs) == 0 && refs == 0,
        "the reply right is taken at the send, with no reply sent");
  check(send(a, msg, kobj, port, 0x5151) == ipc::MACH_SEND_INVALID_DEST,
        "the same send-once reply right is not sent twice");
  ipc::port_deallocate(kobj);

  // With a reply: the right is held through the dispatch and the reply goes through it.
  uint32_t reply_port = ipc::port_allocate(1);
  check(ipc::port_insert_right(reply_port, reply_port, 21) == 0,
        "a send-once reply right for a reply");
  const uint32_t replied = ipc::io_object_port(7);
  mig::g_watch_name = reply_port;
  mig::g_refs_during = -1;
  check(send(a, msg, replied, reply_port, 0x5151) == ipc::MACH_MSG_SUCCESS,
        "a kernel object request that is answered");
  check(mig::g_refs_during == 0, "the reply right is out of the sender while it is answered too");
  uint8_t rcv[64] = {};
  uint32_t got = 0;
  check(ipc::receive_into(reply_port, 2, reinterpret_cast<uint64_t>(rcv), sizeof rcv, &got) ==
            ipc::MACH_MSG_SUCCESS && got == 24,
        "the reply arrives on the send-once reply port");
  uint32_t rid = 0;
  memcpy(&rid, rcv + 20, 4);
  check(rid == 0x5151 + 100, "the reply is the one the service made");
  ipc::port_deallocate(replied);
  ipc::port_deallocate(reply_port);
  ipc::port_deallocate(port);
  mig::g_watch_name = 0;

  if (failures) {
    fprintf(stderr, "replyrighttest: %d failed\n", failures);
    return 1;
  }
  printf("replyrighttest: all ok\n");
  return 0;
}
