// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of darwin::parent_denies (kernel/darwin.cpp): removing an entry asks the
// guest's credentials for write and search permission on the entry's directory (#1978).
//   scripts/test-host.sh
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>

#include "../../kernel/darwin.h"
#include "../../kernel/path.h"

namespace d = idroid::darwin;

static int failures;

static void expect(const char* what, int got, int want) {
  if (got == want) {
    printf("ok   %s\n", what);
    return;
  }
  printf("FAIL %s: %d, want %d\n", what, got, want);
  ++failures;
}

int main() {
  const char* tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = access("/data/local/tmp", W_OK) == 0 ? "/data/local/tmp" : "/tmp";
  std::string root = std::string(tmp) + "/dirpermtest.XXXXXX";
  if (!mkdtemp(root.data())) {
    perror("mkdtemp");
    return 2;
  }
  idroid::path::set_root(root.c_str());
  root = idroid::path::root();  // resolved, as the paths the kernel asks about are
  const std::string dir = root + "/data/dir";
  std::error_code error;
  std::filesystem::create_directories(dir, error);
  if (error) return 2;
  const std::string file = dir + "/file";
  close(open(file.c_str(), O_CREAT | O_WRONLY, 0644));
  chmod(dir.c_str(), 0755);

  // The entry's own directory decides, with the guest's owner and mode.
  expect("a 0755 directory of root's refuses mobile's removal",
         d::parent_denies(file.c_str(), 501, 501), d::EACCES_);
  expect("root may remove", d::parent_denies(file.c_str(), 0, 0), 0);
  chmod(dir.c_str(), 0777);
  expect("a world-writable directory allows it", d::parent_denies(file.c_str(), 501, 501), 0);
  chmod(dir.c_str(), 0755);
  expect("a missing entry is left to the call",
         d::parent_denies((dir + "/none").c_str(), 501, 501), 0);
  expect("a missing directory is left to the call",
         d::parent_denies((root + "/none/file").c_str(), 501, 501), 0);

  // The guest owner is kept in an xattr; a file system without them records none.
  d::set_owner(dir.c_str(), -1, 501, 501);
  struct stat st;
  stat(dir.c_str(), &st);
  d::apply_guest_mode(st, dir.c_str(), -1);
  if (st.st_uid == 501) {
    expect("mobile's own 0755 directory allows it", d::parent_denies(file.c_str(), 501, 501), 0);
    d::set_guest_mode(dir.c_str(), -1, 0655);
    expect("but not without search even for its owner",
           d::parent_denies(file.c_str(), 501, 501), d::EACCES_);
    d::set_guest_mode(dir.c_str(), -1, 0755);
  }

  // A group's directory: write and search come from the group bits.
  d::set_owner(dir.c_str(), -1, 0, 501);
  stat(dir.c_str(), &st);
  d::apply_guest_mode(st, dir.c_str(), -1);
  if (st.st_gid == 501) {
    chmod(dir.c_str(), 0770);
    expect("a group's 0770 directory allows mobile", d::parent_denies(file.c_str(), 501, 501), 0);
    chmod(dir.c_str(), 0750);
    expect("but not without write for the group",
           d::parent_denies(file.c_str(), 501, 501), d::EACCES_);
  }

  std::filesystem::remove_all(root, error);
  if (error) return 2;
  printf(failures ? "FAILED\n" : "done\n");
  return failures != 0;
}
