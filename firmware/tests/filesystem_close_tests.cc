#include "console/uart_log.hh"
#include "doctest.h"
#include "fs/fatfs/fat_file_io.hh"
#include "fs/syscall/filedesc_manager.hh"
#include "fs/syscall/filesystem.hh"
#include "fs/syscall/fs_syscall_proxy.hh"
#include <cerrno>
#include <fcntl.h>
#include <string>

// Filesystem::close() is what fclose(), close() and std::ofstream::close() call. FatFS writes the end of the file
// when closing it, so an error there means data was lost and must reach the caller.
//
// SD and USB files go through FsSyscallProxy to the fake M4 in tests/stubs/fs_proxy.hh.

namespace Filesystem = MetaModule::Filesystem;
namespace FileDescManager = MetaModule::FileDescManager;
using MetaModule::FakeM4;
using MetaModule::FsSyscallProxy;

// Link-time stand-ins for firmware code that these tests don't use
void MetaModule::UartLog::write_stdout(const char *, size_t) {
}

bool fatfs_register_disk(DiskOps *, uint8_t) {
	return true;
}

namespace
{

int open_for_writing(const char *path) {
	FakeM4::reset();
	FileDescManager::init();
	return Filesystem::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0);
}

} // namespace

TEST_CASE("FsSyscallProxy::close returns true only if the M4 closed the file") {
	FsSyscallProxy proxy;
	FIL fil{};
	FakeM4::reset();

	CHECK(proxy.close(&fil) == true);

	FakeM4::close_result = FR_DISK_ERR;
	CHECK(proxy.close(&fil) == false);

	FakeM4::reset();
	FakeM4::close_times_out = true;
	CHECK(proxy.close(&fil) == false);

	FakeM4::reset();
}

TEST_CASE("Filesystem::close reports errors closing SD and USB files") {
	struct Answer {
		std::string name;
		FRESULT result;
		bool times_out;
		int expected_return;
		int expected_errno;
	};

	const Answer answers[] = {
		{"success", FR_OK, false, 0, 0},
		{"disk error", FR_DISK_ERR, false, -1, EIO},
		{"timeout", FR_OK, true, -1, EIO},
	};

	for (auto path : {"sdc:/a.txt", "usb:/a.txt"}) {
		for (auto const &answer : answers) {
			CAPTURE(path);
			CAPTURE(answer.name);

			auto fd = open_for_writing(path);
			REQUIRE(fd >= 0);

			FakeM4::close_result = answer.result;
			FakeM4::close_times_out = answer.times_out;
			errno = 0;
			auto res = Filesystem::close(fd);
			auto err = errno;

			CHECK(res == answer.expected_return);
			CHECK(err == answer.expected_errno);
			CHECK(FakeM4::close_calls == 1);

			// The descriptor is freed whether or not closing succeeded
			CHECK(FileDescManager::filedesc(fd) == nullptr);

			// so closing it again fails without another request to the M4
			CHECK(Filesystem::close(fd) == -1);
			CHECK(FakeM4::close_calls == 1);
		}
	}

	FakeM4::reset();
}
