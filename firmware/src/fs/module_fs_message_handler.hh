#pragma once
#include "core_intercom/intercore_modulefs_message.hh"
#include "drivers/inter_core_comm.hh"
#include "fs/fatfs/fat_file_io.hh"
#include "fs/fatfs/sdcard_ops.hh"
#include "util/overloaded.hh"
#include <optional>

namespace MetaModule
{

struct ModuleFSMessageHandler {

	ModuleFSMessageHandler(IntercoreModuleFS::Message *shared_message_core0,
						   IntercoreModuleFS::Message *shared_message_core1,
						   SDCardOps<SDCardConf> &sdcard)
		: core0{*shared_message_core0}
		, core1{*shared_message_core1}
		, sdcard{sdcard} {
	}

	// A Write response is held back until the SD Card has read the request's buffer. No other
	// request is handled meanwhile, so a failed transfer is reported to the write it belongs to.
	template<uint32_t Chan>
	struct CoreChannel {
		mdrivlib::InterCoreComm<mdrivlib::ICCRoleType::Responder, IntercoreModuleFS::Message, Chan> comm;
		std::optional<IntercoreModuleFS::Message> pending;
	};

	CoreChannel<2> core0;
	CoreChannel<3> core1;
	SDCardOps<SDCardConf> &sdcard;

	// Restored if the write's data did not reach the card
	FIL fil_before_write{};

	void process() {
		if (!send_pending(core0) || !send_pending(core1))
			return;

		// Leave the next request in the queue until the card has programmed the last write
		if (sdcard.busy())
			return;

		process_core(core0);
		if (!core0.pending)
			process_core(core1);
	}

	// Returns false while the held-back response still waits for the SD Card
	bool send_pending(auto &core) {
		if (core.pending) {
			if (sdcard.buffer_in_use())
				return false;
			send(core, finish(*core.pending));
			core.pending.reset();
		}
		return true;
	}

	void process_core(auto &core) {
		auto message = core.comm.get_new_message();

		if (auto response = handle_fatfs_message(message)) {
			if (sdcard.buffer_in_use())
				core.pending = std::move(response);
			else
				send(core, finish(*response));
		}
	}

	IntercoreModuleFS::Message &finish(IntercoreModuleFS::Message &response) {
		if (auto write = std::get_if<IntercoreModuleFS::Write>(&response)) {
			if (sdcard.take_transfer_error()) {
				write->res = FR_DISK_ERR;
				write->bytes_written = 0;

				// f_write() didn't see the error. Truncate the clusters it appended, if any, and
				// restore the file pointer.
				FIL fil_after = write->fil;
				const auto size_before = fil_before_write.obj.objsize;
				if (fil_after.obj.objsize > size_before && f_lseek(&fil_after, size_before) == FR_OK &&
					f_truncate(&fil_after) == FR_OK && f_lseek(&fil_after, fil_before_write.fptr) == FR_OK)
					write->fil = fil_after;
				else
					write->fil = fil_before_write;
			}
		}
		return response;
	}

	void send(auto &core, IntercoreModuleFS::Message const &response) {
		while (!core.comm.send_message(response))
			;
	}

	std::optional<IntercoreModuleFS::Message> handle_fatfs_message(IntercoreModuleFS::Message &message) {
		bool handled = std::visit(
			overloaded{
				[](auto &msg) { return false; },

				// READING:

				[](IntercoreModuleFS::Open &msg) {
					msg.res = f_open(&msg.fil, msg.path.c_str(), msg.access_mode);
					pr_trace(
						"M4: f_open(%p, %.255s, %d) -> %d\n", &msg.fil, msg.path.c_str(), msg.access_mode, msg.res);
					return true;
				},

				[](IntercoreModuleFS::Close &msg) {
					msg.res = f_close(&msg.fil);
					pr_trace("M4: f_close(%p) -> %d\n", &msg.fil, msg.res);
					return true;
				},

				[](IntercoreModuleFS::Seek &msg) {
					auto pos = msg.file_offset;
					if (msg.whence == IntercoreModuleFS::Seek::Whence::CurrentPos) {
						pos += f_tell(&msg.fil);
					} else if (msg.whence == IntercoreModuleFS::Seek::Whence::End) {
						pos += f_size(&msg.fil);
					}
					msg.res = f_lseek(&msg.fil, pos);
					pr_trace("M4: f_lseek(%p, %llu) -> %d\n", &msg.fil, pos, msg.res);
					return true;
				},

				[](IntercoreModuleFS::Read &msg) {
					UINT bytes_read = 0;
					msg.res = f_read(&msg.fil, msg.buffer.data(), msg.buffer.size(), &bytes_read);
					msg.bytes_read = bytes_read;
					pr_trace("M4: f_read(%p, %p, %zu, -> %u) -> %d\n",
							 &msg.fil,
							 msg.buffer.data(),
							 msg.buffer.size(),
							 bytes_read,
							 msg.res);
					return true;
				},

				[](IntercoreModuleFS::GetS &msg) {
					msg.res = f_gets(msg.buffer.data(), (int)msg.buffer.size(), &msg.fil);
					pr_trace("M4: f_gets(%p, %u, %p)-> %p\n", msg.buffer.data(), msg.buffer.size(), &msg.fil, msg.res);
					return true;
				},

				[](IntercoreModuleFS::Stat &msg) {
					msg.res = f_stat(msg.path, &msg.info);
					pr_trace("M4: f_stat(%.255s, ->{sz=%llu}) -> %d\n", msg.path.c_str(), msg.info.fsize, msg.res);
					return true;
				},

				// DIRS

				[](IntercoreModuleFS::OpenDir &msg) {
					msg.res = f_opendir(&msg.dir, msg.path);
					pr_trace("M4: f_opendir(%p, %.255s) -> %d\n", &msg.dir, msg.path.c_str(), msg.res);
					return true;
				},

				[](IntercoreModuleFS::CloseDir &msg) {
					msg.res = f_closedir(&msg.dir);
					pr_trace("M4: f_closedir(%p) -> %d\n", &msg.dir, msg.res);
					return true;
				},

				[](IntercoreModuleFS::ReadDir &msg) {
					msg.res = f_readdir(&msg.dir, &msg.info);
					pr_trace("M4: f_readdir(%p, ->{name=%.255s}) -> %d\n", &msg.dir, msg.info.fname, msg.res);
					return true;
				},

				[](IntercoreModuleFS::FindFirst &msg) {
					msg.res = f_findfirst(&msg.dir, &msg.info, msg.path.data(), msg.pattern.data());

					pr_trace("M4: f_findfirst(%p, ->{name=%.255s}, %.255s, %.255s) -> %d\n",
							 &msg.dir,
							 msg.info.fname,
							 msg.path.data(),
							 msg.pattern.data(),
							 msg.res);
					return true;
				},

				[](IntercoreModuleFS::FindNext &msg) {
					msg.res = f_findnext(&msg.dir, &msg.info);
					pr_trace("M4: f_findnext(%p, ->{name=%.255s}) -> %d\n", &msg.dir, msg.info.fname, msg.res);
					return true;
				},

				[](IntercoreModuleFS::MkDir &msg) {
					msg.res = f_mkdir(msg.path);
					pr_trace("M4: f_mkdir(%.255s) -> %d\n", msg.path.c_str(), msg.res);
					return true;
				},

				[this](IntercoreModuleFS::Write &msg) {
					UINT bytes_written = 0;
					fil_before_write = msg.fil;
					// The A7 doesn't reuse the buffer until it gets the response
					SDCardOps<SDCardConf>::AsyncWriteScope async{sdcard};
					msg.res = f_write(&msg.fil, msg.buffer.data(), msg.buffer.size(), &bytes_written);
					msg.bytes_written = bytes_written;
					pr_trace("M4: f_write(%p, %p, %zu, -> %u) -> %d\n",
							 &msg.fil,
							 msg.buffer.data(),
							 msg.buffer.size(),
							 bytes_written,
							 msg.res);
					return true;
				},

				[](IntercoreModuleFS::Sync &msg) {
					msg.res = f_sync(&msg.fil);
					pr_trace("M4: f_sync(%p) -> %d\n", &msg.fil, msg.res);
					return true;
				},

				[](IntercoreModuleFS::Trunc &msg) {
					msg.res = f_truncate(&msg.fil);
					pr_trace("M4: f_truncate(%p) -> %d\n", &msg.fil, msg.res);
					return true;
				},

				[](IntercoreModuleFS::Puts &msg) {
					msg.bytes_written = f_puts(msg.buffer.data(), &msg.fil);
					pr_trace("M4: f_puts(%p) -> %d\n", &msg.fil, msg.bytes_written);
					return true;
				},

				[](IntercoreModuleFS::Unlink &msg) {
					msg.res = f_unlink(msg.path.data());
					pr_trace("M4: f_unlink(%p) -> %d\n", msg.path.data(), msg.res);
					return true;
				},

				[](IntercoreModuleFS::Rename &msg) {
					msg.res = f_rename(msg.old_path.data(), msg.new_path.data());
					pr_trace("M4: f_rename(%s, %s) -> %d\n", msg.old_path.data(), msg.new_path.data(), msg.res);
					return true;
				},

				[](IntercoreModuleFS::Utime &msg) {
					msg.res = f_utime(msg.path.data(), &msg.info);
					pr_trace(
						"M4: f_utime(%s, %p [tm:%x]) -> %d\n", msg.path.data(), &msg.info, msg.info.ftime, msg.res);
					return true;
				},

			},
			message);

		if (handled) {
			return message;
		} else
			return std::nullopt;
	}
};

} // namespace MetaModule
