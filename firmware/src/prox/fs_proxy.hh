#pragma once
#include "console/pr_dbg.hh"
#include "core_intercom/intercore_modulefs_message.hh"
#include "drivers/inter_core_comm.hh"
#include "drivers/system_reg.hh"
#include <array>
#include <cstring>
#include <optional>
#include <span>

extern "C" uint32_t HAL_GetTick();

// prox's version of src/core_a7/fs_proxy.hh: the A53s' side of the modules' libc file access on the SD card and USB
// drive (fs/syscall/fs_syscall_proxy.cc). The M7 answers, as MP1's M4 does (fs/module_fs_message_handler.hh).
//
// Two channels, as MP1's: one for core 0 and one for the others. Core 0 makes requests from its async tasks
// (async_thread_control.cc). Core 1 makes them from the GUI and its async tasks, which run the tasks of modules that
// play on cores 2 and 3.
// TODO: cores 2 and 3 share core 1's channel, so a module that opens a file in its update() on one of them could
// collide with a request from core 1. (Their requests would also hold up the audio.)

namespace MetaModule
{

namespace StaticBuffers
{
extern std::array<IntercoreModuleFS::IccMessage, 2> module_fs_messages;
extern std::array<uint8_t, 128 * 1024> module_fs_buffer_core0;
extern std::array<uint8_t, 128 * 1024> module_fs_buffer_core1;
} // namespace StaticBuffers

struct FsProxy {

	// Returns a span to the buffer for the current core
	static std::span<char> file_buffer() {
		auto &backing_buffer =
			channel() == 1 ? StaticBuffers::module_fs_buffer_core1 : StaticBuffers::module_fs_buffer_core0;

		return {(char *)backing_buffer.data(), backing_buffer.size()};
	}

	// Same as MP1's
	template<typename ResponseT>
	static std::optional<ResponseT> get_response_or_timeout(IntercoreModuleFS::Message const &message,
															uint32_t timeout = 3000) {
		// Send
		auto start = HAL_GetTick();

		while (!send(message)) {

			if (HAL_GetTick() - start > 3000) {
				pr_dbg("Sending message %zu timed out\n", message.index());
				return {}; //timeout
			}
		}

		// Get Response
		start = HAL_GetTick();

		while (true) {
			auto response = get_message();

			// Ignore empty messages
			IntercoreModuleFS::Message nullmsg = IntercoreModuleFS::None();
			if (response.index() != nullmsg.index()) {

				if (auto type_response = std::get_if<ResponseT>(&response))
					return std::optional<ResponseT>(*type_response);
				else {
					pr_err("ModFS: Got unexpected response type (%zu -> %zu)\n", message.index(), response.index());
					return std::optional<ResponseT>{};
				}
			}

			if (HAL_GetTick() - start > timeout) {
				pr_dbg("Waiting for response timed out\n");
				return {};
			}
		}

		return {};
	}

private:
	// Core 0: channel 0. Cores 1, 2 and 3: channel 1.
	static uint32_t channel() {
		return mdrivlib::get_core_id() == 0 ? 0 : 1;
	}

	// The shared-memory representation is the fixed-layout IccMessage;
	// business logic uses the std::variant Message. Convert at this boundary.
	static bool send(IntercoreModuleFS::Message const &message) {
		if (channel() == 1)
			return comm_core1.send_message(IntercoreModuleFS::IccMessage{message});
		else
			return comm_core0.send_message(IntercoreModuleFS::IccMessage{message});
	}

	static IntercoreModuleFS::Message get_message() {
		if (channel() == 1)
			return comm_core1.get_new_message().to_variant();
		else
			return comm_core0.get_new_message().to_variant();
	}

	// (The M7's ModuleFSMessageHandler's)
	static constexpr uint32_t IPCC_ChanCore0 = 2;
	static constexpr uint32_t IPCC_ChanCore1 = 3;

	using CommModuleFS0 =
		mdrivlib::InterCoreComm<mdrivlib::ICCRoleType::Initiator, IntercoreModuleFS::IccMessage, IPCC_ChanCore0>;

	using CommModuleFS1 =
		mdrivlib::InterCoreComm<mdrivlib::ICCRoleType::Initiator, IntercoreModuleFS::IccMessage, IPCC_ChanCore1>;

	static inline CommModuleFS0 comm_core0{StaticBuffers::module_fs_messages[0]};
	static inline CommModuleFS1 comm_core1{StaticBuffers::module_fs_messages[1]};
};

} // namespace MetaModule
