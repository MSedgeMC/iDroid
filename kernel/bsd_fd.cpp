// SPDX-License-Identifier: GPL-3.0-or-later

// getdirentries64: Linux getdents64 entries repacked as Darwin's struct dirent (8-byte
// records, 64-bit inode), and the directory offset bookkeeping of XNU's
// getdirentries_common. fpathconf: what XNU answers about a descriptor, which for a
// pipe or a socket is only its buffer size.
#include "bsd_fd.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

#include "darwin.h"

namespace idroid::bsd_fd {
namespace d = idroid::darwin;

bool listed_at(const uint8_t* block, size_t used, size_t* at, Listed* out) {
  // Darwin's record: d_ino, d_seekoff, d_reclen, d_namlen, d_type, d_name, 8-aligned.
  if (*at + 21 > used) return false;
  uint16_t reclen, namlen;
  memcpy(&reclen, block + *at + 16, 2);
  memcpy(&namlen, block + *at + 18, 2);
  // The name is terminated inside the record: 21 bytes of header, then the name and its NUL,
  // rounded up to eight. A record shorter than that is not one this module wrote.
  if (reclen < 22 || *at + reclen > used || reclen < 22 + namlen) return false;
  memcpy(&out->ino, block + *at, 8);
  out->namlen = namlen;
  out->name = reinterpret_cast<const char*>(block + *at + 21);
  *at += reclen;
  return true;
}

bool listed_is_dot(const Listed& e) {
  return (e.namlen == 1 && e.name[0] == '.') || (e.namlen == 2 && e.name[0] == '.' && e.name[1] == '.');
}

int64_t getdirentries64(int fd, uint8_t* out, size_t cap, int64_t* base, int* err) {
  // Where the block starts: XNU's getdirentries_common returns loff, the offset before
  // the read, in basep (getdirentries(2): "the position of the block read").
  off_t start = lseek(fd, 0, SEEK_CUR);
  if (start < 0) {
    *err = d::err(errno);
    return -1;
  }
  char buf[8192];
  size_t used = 0;
  while (true) {
    off_t pos = lseek(fd, 0, SEEK_CUR);
    long n = syscall(SYS_getdents64, fd, buf, sizeof buf < cap ? sizeof buf : cap);
    if (n < 0) {
      *err = d::err(errno);
      return -1;
    }
    if (n == 0) break;
    long i = 0;
    bool full = false;
    while (i < n) {
      auto* e = reinterpret_cast<struct dirent64*>(buf + i);
      size_t namlen = strlen(e->d_name);
      // Darwin's record: d_ino, d_seekoff, d_reclen, d_namlen, d_type, d_name, 8-aligned.
      size_t rec = (8 + 8 + 2 + 2 + 1 + namlen + 1 + 7) & ~size_t{7};
      if (used + rec > cap) {
        lseek(fd, pos, SEEK_SET);  // resume at this entry next time
        full = true;
        break;
      }
      uint8_t* r = out + used;
      uint64_t ino = e->d_ino, seek = static_cast<uint64_t>(e->d_off);
      uint16_t reclen = static_cast<uint16_t>(rec), nl = static_cast<uint16_t>(namlen);
      memcpy(r, &ino, 8);
      memcpy(r + 8, &seek, 8);
      memcpy(r + 16, &reclen, 2);
      memcpy(r + 18, &nl, 2);
      r[20] = e->d_type;
      memcpy(r + 21, e->d_name, namlen + 1);
      if (rec > 21 + namlen + 1) memset(r + 21 + namlen + 1, 0, rec - (21 + namlen + 1));
      used += rec;
      pos = e->d_off;
      i += e->d_reclen;
    }
    if (full && used == 0) {
      *err = d::EINVAL_;
      return -1;
    }
    if (full || used) {
      if (!full) lseek(fd, pos, SEEK_SET);
      break;
    }
  }
  if (base) *base = start;
  return static_cast<int64_t>(used);
}

namespace {

// The names ikernel keeps for a vnode, by Darwin's _PC_* number (index 0 unused):
// vn_pathconf asks the file system, and these are what APFS answers. 14,
// _PC_AUTH_OPAQUE_NP, is the mount's (not opaque).
constexpr int64_t kVnodeVals[] = {0, 32767, 255, 255, 255, 1024, 512, 1, 0, 0, 0, 1, 1, 64, 0};

enum class Kind { Vnode, Pipe, Socket, Other };

// What an fd's /proc target says it is: "pipe:[123]", "socket:[123]",
// "anon_inode:[eventfd]" or a path.
Kind kind_of(const char* target) {
  if (strncmp(target, "pipe:", 5) == 0) return Kind::Pipe;
  if (strncmp(target, "socket:", 7) == 0) return Kind::Socket;
  if (strncmp(target, "anon_inode:", 11) == 0) return Kind::Other;
  return Kind::Vnode;
}

int answer(Kind kind, int name, int64_t* value) {
  switch (kind) {
    case Kind::Pipe:
    case Kind::Socket:
      if (name != kPcPipeBuf) return d::EINVAL_;
      *value = kPipeBuf;
      return 0;
    case Kind::Vnode:
      if (name < 0 || name >= static_cast<int>(sizeof kVnodeVals / sizeof kVnodeVals[0]))
        return d::EINVAL_;
      *value = kVnodeVals[name];
      return 0;
    case Kind::Other:
      return d::EINVAL_;
  }
  return d::EINVAL_;
}

}  // namespace

int fpathconf_answer(int fd, int name, int64_t* value) {
  char proc[32], target[256];
  snprintf(proc, sizeof proc, "/proc/self/fd/%d", fd);
  ssize_t n = readlink(proc, target, sizeof target - 1);
  if (n < 0) return d::EBADF_;
  target[n] = 0;
  return answer(kind_of(target), name, value);
}

int pathconf_vnode(int name, int64_t* value) { return answer(Kind::Vnode, name, value); }

}  // namespace idroid::bsd_fd
