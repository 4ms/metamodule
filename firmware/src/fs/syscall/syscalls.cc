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

// Called by newlib's _mkdir_r(), which copies errno into the reent struct it's given
int _mkdir(const char *path, mode_t /*mode*/) {
	auto res = MetaModule::Filesystem::mkdir(path);
	if (res < 0) {
		pr_dbg("mkdir(%s) returned %d\n", path, res);
		// Can debug fs errors here
	}
	return res;
}

// newlib declares mkdir() in sys/stat.h but leaves it to the host.
// Plugins built with SDK v2.5 call _mkdir_r() directly so errno is set in the plugin;
// older plugins call this. Calling _mkdir_r here also links it in for the plugin API.
int mkdir(const char *path, mode_t mode) {
	return _mkdir_r(_REENT, path, mode);
}

// newlib declares fsync() in unistd.h but leaves it to the host, and has no _fsync_r().
// This one works like newlib's other _r() functions: it copies errno into the reent struct
// it's given. Plugins call it with their own reent struct, so errno is set in the plugin.
// noinline: fsync() calls it, which keeps it linked in for the plugin API.
__attribute__((noinline)) int _fsync_r(struct _reent *r, int fd) {
	errno = 0;
	auto res = MetaModule::Filesystem::fsync(fd);
	if (res < 0) {
		pr_dbg("fsync(%d) returned %d\n", fd, res);
		if (errno != 0)
			r->_errno = errno;
	}
	return res;
}

int fsync(int fd) {
	return _fsync_r(_REENT, fd);
}
}
