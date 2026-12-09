#include "console/pr_dbg.hh"
#include "filesystem.hh"
#include <cstdio>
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

// Not a newlib syscall: newlib declares mkdir() in sys/stat.h but leaves it to the host
int mkdir(const char *path, mode_t /*mode*/) {
	auto res = MetaModule::Filesystem::mkdir(path);
	if (res < 0) {
		pr_dbg("mkdir(%s) returned %d\n", path, res);
		// Can debug fs errors here
	}
	return res;
}

// Not a newlib syscall: newlib declares fsync() in unistd.h but leaves it to the host
int fsync(int fd) {
	auto res = MetaModule::Filesystem::fsync(fd);
	if (res < 0) {
		pr_dbg("fsync(%d) returned %d\n", fd, res);
		// Can debug fs errors here
	}
	return res;
}
}
