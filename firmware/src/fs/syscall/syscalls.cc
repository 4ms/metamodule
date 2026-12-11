#include "console/pr_dbg.hh"
#include "filesystem.hh"
#include <cerrno>
#include <cstdio>
#include <reent.h>
#include <sys/stat.h>
#include <unistd.h>

// These are used by newlib to provide libc filesystem and io functions

extern "C" {
int _open(const char *filename, int flags, int mode) {
	auto res = MetaModule::Filesystem::open(filename, flags, mode);
	if (res < 0) {
		pr_dbg("open(%s) returned %d\n", filename, res);
		// Can debug fs errors here
	}
	return res;
}

int _close(int fd) {
	auto res = MetaModule::Filesystem::close(fd);
	if (res < 0) {
		pr_dbg("close(%d) returned %d\n", fd, res);
		// Can debug fs errors here
	}
	return res;
}

int _lseek(int fd, int offset, int whenc) {
	auto res = MetaModule::Filesystem::lseek(fd, offset, whenc);
	if (res < 0) {
		pr_dbg("lseek(%d) returned %d\n", fd, res);
		// Can debug fs errors here
	}
	return res;
}

int _read(int fd, char *ptr, int len) {
	auto res = MetaModule::Filesystem::read(fd, ptr, len);
	if (res < 0) {
		pr_dbg("read(%d) returned %d\n", fd, res);
		// Can debug fs errors here
	}
	return res;
}

int _fstat(int fd, struct stat *st) {
	auto res = MetaModule::Filesystem::fstat(fd, st);
	if (res < 0) {
		pr_dbg("fstat(%d) returned %d\n", fd, res);
		// Can debug fs errors here
	}
	return res;
}

int _isatty(int fd) {
	auto res = MetaModule::Filesystem::isatty(fd);
	if (res < 0) {
		pr_dbg("isatty(%d) returned %d\n", fd, res);
		// Can debug fs errors here
	}
	return res;
}

int _stat(const char *filename, struct stat *st) {
	auto res = MetaModule::Filesystem::stat(filename, st);
	if (res < 0) {
		pr_dbg("stat(%s) returned %d\n", filename, res);
		// Can debug fs errors here
	}
	return res;
}

int _write(int fd, const char *ptr, int len) {
	auto res = MetaModule::Filesystem::write(fd, ptr, len);
	if (res < 0) {
		pr_dbg("write(%d) returned %d\n", fd, res);
		// Can debug fs errors here
	}
	return res;
}

int _unlink(const char *path) {
	auto res = MetaModule::Filesystem::unlink(path);
	if (res < 0) {
		pr_dbg("unlink(%s) returned %d\n", path, res);
		// Can debug fs errors here
	}
	return res;
}

int _mkdir(const char *path, mode_t /*mode*/) {
	auto res = MetaModule::Filesystem::mkdir(path);
	if (res < 0) {
		pr_dbg("mkdir(%s) returned %d\n", path, res);
		// Can debug fs errors here
	}
	return res;
}

int _fsync(int fd) {
	auto res = MetaModule::Filesystem::fsync(fd);
	if (res < 0) {
		pr_dbg("fsync(%d) returned %d\n", fd, res);
		// Can debug fs errors here
	}
	return res;
}
}

namespace
{

// Runs one of the syscalls above and, if it fails, puts the errno it set into r.
//
// The syscalls set errno.h's errno, which is the current reent struct's (*__errno()). A plugin passes its own reent
// struct to the _r() functions below, so this is how errno gets set in the plugin. The current errno is put back
// as it was, so a call that succeeds doesn't change it.
template<typename F>
auto syscall_r(struct _reent *r, F &&syscall) {
	int saved = errno;
	errno = 0;
	auto res = syscall();
	int err = errno;
	errno = saved;
	if (res < 0 && err != 0)
		r->_errno = err;
	return res;
}

} // namespace

// The reentrant syscalls that newlib's libc (the firmware's and each plugin's) calls.
//
// These replace newlib's own _r() functions (reent/*r.c), which don't use errno.h's errno: they read a global variable
// named errno that the syscalls are expected to set. Ours set errno.h's errno instead, so newlib's versions never
// saw an error and a plugin's errno was never set. Defining them here keeps newlib's out of the link.
//
// noinline: _mkdir_r and _fsync_r are only called from mkdir() and fsync() below. They must stay as functions for the
// plugin API.
extern "C" {
__attribute__((noinline)) int _open_r(struct _reent *r, const char *filename, int flags, int mode) {
	return syscall_r(r, [&] { return _open(filename, flags, mode); });
}

__attribute__((noinline)) int _close_r(struct _reent *r, int fd) {
	return syscall_r(r, [&] { return _close(fd); });
}

__attribute__((noinline)) _off_t _lseek_r(struct _reent *r, int fd, _off_t offset, int whence) {
	return syscall_r(r, [&] { return (_off_t)_lseek(fd, offset, whence); });
}

__attribute__((noinline)) _ssize_t _read_r(struct _reent *r, int fd, void *ptr, size_t len) {
	return syscall_r(r, [&] { return (_ssize_t)_read(fd, (char *)ptr, len); });
}

__attribute__((noinline)) _ssize_t _write_r(struct _reent *r, int fd, const void *ptr, size_t len) {
	return syscall_r(r, [&] { return (_ssize_t)_write(fd, (const char *)ptr, len); });
}

__attribute__((noinline)) int _fstat_r(struct _reent *r, int fd, struct stat *st) {
	return syscall_r(r, [&] { return _fstat(fd, st); });
}

__attribute__((noinline)) int _isatty_r(struct _reent *r, int fd) {
	return syscall_r(r, [&] { return _isatty(fd); });
}

__attribute__((noinline)) int _stat_r(struct _reent *r, const char *filename, struct stat *st) {
	return syscall_r(r, [&] { return _stat(filename, st); });
}

__attribute__((noinline)) int _unlink_r(struct _reent *r, const char *path) {
	return syscall_r(r, [&] { return _unlink(path); });
}

__attribute__((noinline)) int _mkdir_r(struct _reent *r, const char *path, int mode) {
	return syscall_r(r, [&] { return _mkdir(path, mode); });
}

// newlib has no fsync() or _fsync_r()
__attribute__((noinline)) int _fsync_r(struct _reent *r, int fd) {
	return syscall_r(r, [&] { return _fsync(fd); });
}

// newlib declares mkdir() in sys/stat.h but leaves it to the host.
// Plugins built with SDK v2.5 call _mkdir_r() directly so errno is set in the plugin; older plugins call this.
int mkdir(const char *path, mode_t mode) {
	return _mkdir_r(_REENT, path, mode);
}

// newlib declares fsync() in unistd.h but leaves it to the host
int fsync(int fd) {
	return _fsync_r(_REENT, fd);
}
}
