// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of the resolver's loopback datagrams through kernel/bsd_net.cpp (built for
// Android, run on the device, or on arm64 Linux). mDNSResponder queries 127.0.0.1:53,
// where idroid-dns listens: Android's loopback is shared by every app and denies a port
// below 1024, so the kernel keeps the port to iDroid by naming it a local datagram socket
// in the app's own directory (lo_convert). A query and its answer must cross, a resolver
// restart must be reconnectable, and a UDP connect before the resolver listens must
// succeed, as XNU's does, with the refusal on a later send.
//   scripts/test-host.sh
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>

#include "../../kernel/gen/trap_names.inc"
#include "../../kernel/commpage.h"
#include "../../kernel/darwin.h"
#include "../../kernel/identity.h"
#include "../../kernel/path.h"
#include "../../kernel/proc.h"
#include "../../kernel/trap.h"
#include "../../kernel/vm.h"

static std::string test_root = "/";
static std::string g_shm_dir = "/unused";
static uint32_t route_addr;  // the IPv4 source address, 0 when there is no route
static int route_source = -1;
static uint64_t mock_time = 1000;

namespace idroid {
char g_exe_path[1024] = "/data/local/tmp/idroid/socktest";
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
  abort();
}
namespace path {
const char* root() { return test_root.c_str(); }
const char* shm_dir() { return g_shm_dir.c_str(); }
size_t root_len() { return 1; }
int resolve(const char* guest, bool, char* host_out, char*, const char*, bool) {
  snprintf(host_out, kMax, "%s", guest);
  return 0;
}
}  // namespace path
namespace memobj {
bool prepare_write(uint64_t, uint64_t) { return false; }
}  // namespace memobj
namespace kevent {
bool watch_network(int fd) {
  route_source = fd;
  return true;
}
void wake_timers() {}
void socket_waiting(int) {}
void socket_ready(int) {}
void socket_connecting(int) {}
void fd_replaced(int) {}
}  // namespace kevent
// bsd_net.cpp asks torch whether a socket fd is a writable /dev/idroid-torch descriptor, to
// refuse SCM_RIGHTS of its opener-scoped write access (kernel/torch.cpp). This test is not of
// torch, and no /dev/idroid-torch is opened here, so neither answer ever matches.
namespace torch {
bool is_inherited_writable(int) { return false; }
bool is_writable_fd(int) { return false; }
}  // namespace torch
namespace wifi {
bool enabled() { return false; }
int open_kev_socket() { return -1; }
void on_fd_closed(int) {}
}  // namespace wifi
namespace commpage {
uint64_t absolute_time() { return mock_time; }
}  // namespace commpage
namespace identity {
bool ios() { return false; }
}  // namespace identity
namespace proc {
Cred& cred() {
  static Cred c{};
  return c;
}
int32_t self_pid() { return 10; }
uint64_t start_abstime_of(int32_t) { return 500; }
int snapshot_net(NetSnapshot* out, int max_out) {
  if (!out || max_out < 1) return 0;
  NetSnapshot s{};
  s.pid = 42;
  s.uid = 501;
  snprintf(s.comm, sizeof s.comm, "demo");
  s.tcp_rx_bytes = 2048;
  s.tcp_tx_bytes = 512;
  s.tcp_rx_packets = 2;
  s.tcp_tx_packets = 1;
  out[0] = s;
  return 1;
}
}  // namespace proc
}  // namespace idroid

namespace idroid::trap {
bool net_call(int n, const uint64_t* a, Sys* out);
uint32_t net_ipv4_source() { return route_addr; }
bool copy_in(void* dst, uint64_t src, size_t n) {
  if (!vm::range_in_guest(src, n)) return false;
  memcpy(dst, reinterpret_cast<void*>(src), n);
  return true;
}
bool copy_out(uint64_t dst, const void* src, size_t n) {
  if (!vm::range_in_guest(dst, n)) return false;
  memcpy(reinterpret_cast<void*>(dst), src, n);
  return true;
}
}

using namespace idroid;
using namespace idroid::gen;

// The guest's memory is the host's here, at an address in the guest range.
static uint8_t* gmem;
static uint64_t G(size_t off) { return reinterpret_cast<uint64_t>(gmem + off); }
template <typename T>
static T* P(size_t off) { return reinterpret_cast<T*>(gmem + off); }

constexpr size_t kLen = 256, kAddr = 512, kPeer = 1024, kData = 1536;
static int failures;

static void check(const char* what, bool ok) {
  printf("%s: %s\n", what, ok ? "ok" : "FAILED");
  if (!ok) ++failures;
}

static bool guest_map() {
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
  const uint64_t hints[] = {vm::kGuestLo, vm::kGuestLo + (1ull << 32), vm::kGuestLo + (1ull << 33)};
  for (uint64_t hint : hints) {
    void* p = mmap(reinterpret_cast<void*>(hint), 1 << 20, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p != MAP_FAILED) {
      gmem = static_cast<uint8_t*>(p);
      return true;
    }
  }
  perror("mmap guest memory");
  return false;
}

static trap::Sys call(int n, std::initializer_list<uint64_t> args) {
  uint64_t a[8] = {};
  size_t i = 0;
  for (uint64_t v : args) a[i++] = v;
  trap::Sys r;
  if (!trap::net_call(n, a, &r)) return trap::Sys::fail(-1);
  return r;
}

// Darwin's sockaddr_in: a length byte, a family byte, then the port and address, the
// same as the host's after those two.
static void darwin_in(size_t off, uint16_t port, uint32_t addr) {
  uint8_t* p = gmem + off;
  memset(p, 0, 16);
  p[0] = 16;
  p[1] = 2;
  memcpy(p + 2, &port, 2);
  memcpy(p + 4, &addr, 4);
}
// The resolver path of issue #210: mDNSResponder queries 127.0.0.1:53, where
// idroid-dns listens. Both are guest sockets; the kernel keeps port 53 to iDroid by
// naming it a local datagram socket in the app's own directory (lo_convert).
static void loopback_dns() {
  char dir[] = "/tmp/idroid-loop-XXXXXX";
  if (!mkdtemp(dir)) { check("loopback: temporary directory", false); return; }
  g_shm_dir = dir;

  // idroid-dns binds the DNS server port.
  int server = static_cast<int>(call(B_socket, {2, SOCK_DGRAM, 0}).v0);
  darwin_in(kAddr, htons(53), htonl(INADDR_LOOPBACK));
  trap::Sys r = call(B_bind, {static_cast<uint64_t>(server), G(kAddr), 16});
  check("loopback: bind resolver 127.0.0.1:53", r.err == 0);

  // mDNSResponder sends a query from an unbound socket.
  int client = static_cast<int>(call(B_socket, {2, SOCK_DGRAM, 0}).v0);
  memcpy(gmem + kData, "ping", 4);
  r = call(B_sendto, {static_cast<uint64_t>(client), G(kData), 4, 0, G(kAddr), 16});
  check("loopback: query sent to the resolver", r.err == 0 && r.v0 == 4);

  *P<uint32_t>(kLen) = 16;
  r = call(B_recvfrom, {static_cast<uint64_t>(server), G(kData), 16, 0, G(kPeer), G(kLen)});
  check("loopback: resolver receives the query",
        r.err == 0 && r.v0 == 4 && !memcmp(P<char>(kData), "ping", 4));
  uint16_t client_port = 0;
  memcpy(&client_port, gmem + kPeer + 2, 2);
  check("loopback: query comes from 127.0.0.1:<client port>",
        gmem[kPeer + 1] == 2 && *P<uint32_t>(kPeer + 4) == htonl(INADDR_LOOPBACK) && client_port != 0);

  memcpy(gmem + kData, "pong", 4);
  r = call(B_sendto, {static_cast<uint64_t>(server), G(kData), 4, 0, G(kPeer), *P<uint32_t>(kLen)});
  check("loopback: resolver replies to the query's source", r.err == 0 && r.v0 == 4);

  *P<uint32_t>(kLen) = 16;
  r = call(B_recvfrom, {static_cast<uint64_t>(client), G(kData), 16, 0, G(kPeer), G(kLen)});
  check("loopback: client receives the answer",
        r.err == 0 && r.v0 == 4 && !memcmp(P<char>(kData), "pong", 4));
  check("loopback: answer comes from 127.0.0.1:53",
        gmem[kPeer + 1] == 2 && *P<uint32_t>(kPeer + 4) == htonl(INADDR_LOOPBACK) &&
        *P<uint16_t>(kPeer + 2) == htons(53));

  // Darwin's UDP connect succeeds before anyone listens; the refusal comes on a later
  // send. The resolver may connect before idroid-dns has bound.
  int early = static_cast<int>(call(B_socket, {2, SOCK_DGRAM, 0}).v0);
  darwin_in(kAddr, htons(54), htonl(INADDR_LOOPBACK));
  r = call(B_connect, {static_cast<uint64_t>(early), G(kAddr), 16});
  check("loopback: connect to a UDP port with no listener succeeds", r.err == 0);

  // It works once the server is there.
  int late = static_cast<int>(call(B_socket, {2, SOCK_DGRAM, 0}).v0);
  r = call(B_bind, {static_cast<uint64_t>(late), G(kAddr), 16});
  check("loopback: bind the late resolver 127.0.0.1:54", r.err == 0);
  memcpy(gmem + kData, "late", 4);
  r = call(B_sendto, {static_cast<uint64_t>(early), G(kData), 4, 0, 0, 0});
  check("loopback: connected send reaches the late resolver", r.err == 0 && r.v0 == 4);
  *P<uint32_t>(kLen) = 16;
  r = call(B_recvfrom, {static_cast<uint64_t>(late), G(kData), 16, 0, G(kPeer), G(kLen)});
  check("loopback: late resolver receives it",
        r.err == 0 && r.v0 == 4 && !memcmp(P<char>(kData), "late", 4));

  // The resolver restarts (KeepAlive) while mDNSResponder keeps its connected socket.
  int conn = static_cast<int>(call(B_socket, {2, SOCK_DGRAM, 0}).v0);
  darwin_in(kAddr, htons(53), htonl(INADDR_LOOPBACK));
  r = call(B_connect, {static_cast<uint64_t>(conn), G(kAddr), 16});
  check("loopback: connect to the running resolver", r.err == 0);
  memcpy(gmem + kData, "one", 3);
  r = call(B_sendto, {static_cast<uint64_t>(conn), G(kData), 3, 0, 0, 0});
  *P<uint32_t>(kLen) = 16;
  r = call(B_recvfrom, {static_cast<uint64_t>(server), G(kData), 16, 0, G(kPeer), G(kLen)});
  check("loopback: connected query reaches the resolver", r.err == 0 && r.v0 == 3);
  close(server);
  server = static_cast<int>(call(B_socket, {2, SOCK_DGRAM, 0}).v0);
  r = call(B_bind, {static_cast<uint64_t>(server), G(kAddr), 16});
  check("loopback: resolver rebinds after a restart", r.err == 0);
  memcpy(gmem + kData, "two", 3);
  r = call(B_sendto, {static_cast<uint64_t>(conn), G(kData), 3, 0, 0, 0});
  check("loopback: send after the resolver restart", r.err == 0 && r.v0 == 3);
  *P<uint32_t>(kLen) = 16;
  r = call(B_recvfrom, {static_cast<uint64_t>(server), G(kData), 16, 0, G(kPeer), G(kLen)});
  check("loopback: restarted resolver receives it", r.err == 0 && r.v0 == 3);

  close(server);
  close(client);
  close(early);
  close(late);
  close(conn);
  g_shm_dir = "/unused";
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  if (!guest_map()) return 1;
  loopback_dns();
  printf("loopbacktest: %s\n", failures ? "FAILED" : "all ok");
  return failures ? 1 : 0;
}
