// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of Mach task_info (MIG_task_info_from_user = 3405, kernel/mig.cpp): the
// TASK_VM_INFO reply carries the number of words XNU's struct has for what the caller asked
// (rev7, 94 words), a count below rev0 is KERN_INVALID_ARGUMENT, and limit_bytes_remaining
// agrees with memorystatus_available_memory's answer (mig::self_limit_bytes_remaining).
//   scripts/test-host.sh
#include <unistd.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../../kernel/gen/mig_names.inc"
#include "../../kernel/ipc.h"
#include "../../kernel/iokit.h"
#include "../../kernel/memobj.h"
#include "../../kernel/mig.h"
#include "../../kernel/proc.h"
#include "../../kernel/vm.h"

namespace idroid {

uint32_t g_log_mask = 0;
char g_exe_path[1024] = "taskinfotest";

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

// What kernel/mig.cpp uses from the rest of ikernel; this test links it alone.
namespace vm {
int map_anon(uint64_t*, uint64_t, uint64_t, uint32_t, int) { return 1; }
int protect(uint64_t, uint64_t, int) { return 0; }
int deallocate(uint64_t, uint64_t) { return 0; }
bool write_held(uint64_t) { return false; }
uint64_t mapped_bytes() { return 0; }
}  // namespace vm

namespace ipc {
int current_task() { return 0; }
int32_t pid_of_task(int) { return getpid(); }
uint32_t task_port_name(int, int32_t) { return 0; }
int host_special_get(int, uint32_t*) { return 4; }
int host_special_set(int, uint32_t) { return 0; }
int special_port_get(int, int, uint32_t*) { return 4; }
int special_port_set(int, int, uint32_t) { return 0; }
uint32_t semaphore_create(int32_t) { return 0; }
uint64_t semaphore_destroy(uint32_t) { return 0; }
void eventlink_create(uint32_t[2]) {}
uint64_t eventlink_destroy(uint32_t) { return 0; }
uint64_t eventlink_associate(uint32_t, uint8_t) { return 0; }
int registered_get(int, int, uint32_t*) { return 4; }
int registered_set(int, int, uint32_t) { return 0; }
int port_deallocate(uint32_t) { return 0; }
int port_get_refs(int, uint32_t, uint32_t, uint32_t*) { return 4; }
int port_get_context(uint32_t, uint64_t*) { return 4; }
int port_set_context(uint32_t, uint64_t) { return 0; }
mig::Kobj kobject_of(uint32_t, uint64_t*) { return mig::Kobj::kNone; }
uint32_t kobject_port(mig::Kobj, uint64_t) { return 0; }
void processor_set_counts(uint32_t& tasks, uint32_t& threads) { tasks = 1; threads = 1; }
bool port_space_basic_info(int, uint32_t& table_size, uint32_t& inuse) { table_size = 0; inuse = 0; return false; }
}  // namespace ipc

namespace proc {
int32_t self_pid() { return getpid(); }
void stay_if_ending() {}
int32_t asid_of_pid(int32_t) { return 100000; }
bool cred_of_pid(int32_t, Cred*) { return false; }
Cred& cred() { static Cred c{}; return c; }
int32_t host_pid_of(int32_t) { return -1; }
int task_of_pid(int32_t) { return -1; }
int32_t memorystatus_level() { return 0; }
bool host_mem_available_bytes(uint64_t*) { return false; }
int task_suspend_resume(int, bool) { return 0; }
bool crash_report(int, int, uint64_t, uint64_t, uint64_t, uint64_t) { return false; }
int darwin_signal_to_linux(int s) { return s; }
void note_exit(int) {}
}  // namespace proc

namespace memobj {
int make_entry(uint64_t*, uint64_t, uint32_t, uint32_t, uint32_t*) { return 4; }
int map_entry(uint64_t, uint64_t*, uint64_t, uint64_t, uint32_t, uint64_t, bool, int) { return 4; }
int map_entry_remote(int, uint64_t, uint64_t*, uint64_t, uint64_t, uint32_t, uint64_t, bool, int) { return 4; }
int remap_remote(int, uint64_t*, uint64_t, uint64_t, uint32_t, uint64_t, bool, int*, int*) { return 4; }
int remap(uint64_t*, uint64_t, uint64_t, uint32_t, uint64_t, bool, int*, int*) { return 4; }
int vm_copy(uint64_t, uint64_t, uint64_t) { return 4; }
Ledger ledger_of(uint64_t) { return Ledger::kNone; }
int logical_prot(uint64_t, int p) { return p; }
bool cow_fault(uint64_t) { return false; }
bool region(uint64_t, Region*) { return false; }
}  // namespace memobj

namespace identity {
bool ios() { return true; }
}  // namespace identity

namespace isa_compat {
void note_copy(uint64_t, uint64_t, uint64_t) {}
}  // namespace isa_compat

namespace trap {
bool entitlement(const char*, const char*, char*, size_t) { return false; }
int32_t audit_auid_of(int32_t) { return -1; }
}  // namespace trap

int thread_suspend_port(uint32_t) { return 4; }
int thread_resume_port(uint32_t) { return 4; }
int thread_get_state_port(uint32_t, uint32_t, uint32_t*, uint32_t*) { return 4; }
int thread_info_port(uint32_t, int32_t, uint32_t*, uint32_t*) { return 4; }

namespace iokit {
bool serve(mig::Kobj, const mig::Request&, mig::ReplySpec&) { return false; }
}  // namespace iokit

}  // namespace idroid

using namespace idroid;

namespace {

int g_bad = 0;

void check(bool ok, const char* what) {
  printf("%s %s\n", ok ? "ok" : "FAIL", what);
  g_bad += !ok;
}

// Asks the kernel's task port for `flavor` with room for `count` words, as a MIG request
// from the guest would. Returns the reply's return code and the words that came back.
uint32_t ask(int32_t flavor, uint32_t count, uint32_t* got, int32_t* words) {
  uint32_t args[2] = {static_cast<uint32_t>(flavor), count};
  mig::Request rq{};
  rq.id = gen::MIG_task_info_from_user;
  rq.data = reinterpret_cast<const uint8_t*>(args);
  rq.data_size = sizeof args;
  rq.kobj_data = 0;  // the calling task: ipc::pid_of_task(0) is this process
  trap::Ctx c{};
  uint8_t reply[4096] = {};
  uint32_t size = 0;
  uint64_t notifier = 0;
  if (mig::serve(c, mig::Kobj::kTask, rq, reply, sizeof reply, &size, &notifier) != 0) return 0xffffffffu;
  uint32_t ret;
  memcpy(&ret, reply + 32, 4);  // header 24, NDR 8, RetCode
  memcpy(got, reply + 36, 4);   // then the count, then the struct
  if (words) memcpy(words, reply + 40, *got * 4);
  return ret;
}

}  // namespace

int main() {
  // The whole struct: rev7 is 94 words (376 bytes), and every one comes back.
  {
    uint32_t got = 0;
    int32_t v[94] = {};
    uint32_t ret = ask(22, 94, &got, v);
    check(ret == 0, "TASK_VM_INFO with count 94 succeeds");
    check(got == 94, "TASK_VM_INFO answers all 94 words of rev7");
    uint64_t limit = 0;
    memcpy(&limit, reinterpret_cast<uint8_t*>(v) + 336, 8);
    check(limit != 0, "limit_bytes_remaining is not zero");
    check(limit < (1ull << 63), "limit_bytes_remaining has no sign bit");
    uint64_t now = mig::self_limit_bytes_remaining();
    uint64_t diff = limit > now ? limit - now : now - limit;
    check(diff <= (64ull << 20), "limit_bytes_remaining agrees with memorystatus_available_memory");
  }
  // A rev0 caller gets rev0, not the whole struct.
  {
    uint32_t got = 0;
    uint32_t ret = ask(22, 37, &got, nullptr);
    check(ret == 0 && got == 37, "TASK_VM_INFO with count 37 answers 37 words");
  }
  // Below rev0 XNU answers KERN_INVALID_ARGUMENT (4), and so does this.
  {
    uint32_t got = 0;
    uint32_t ret = ask(22, 36, &got, nullptr);
    check(ret == 4, "TASK_VM_INFO with count 36 is KERN_INVALID_ARGUMENT");
  }
  // More room than the struct: still only the struct, as XNU caps at TASK_VM_INFO_COUNT.
  {
    uint32_t got = 0;
    uint32_t ret = ask(22, 128, &got, nullptr);
    check(ret == 0 && got == 94, "TASK_VM_INFO caps a larger count at 94 words");
  }
  printf(g_bad ? "taskinfotest: FAILED\n" : "taskinfotest: all ok\n");
  return g_bad ? 1 : 0;
}
