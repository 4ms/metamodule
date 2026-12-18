#pragma once
#include "fw_update/manifest_parse.hh"
#include "fw_update/updater_proxy.hh"
#include "gui/helpers/lv_helpers.hh"
#include "gui/pages/confirm_popup.hh"
#include "gui/pages/system_menu_tab_base.hh"
#include "gui/slsexport/meta5/ui.h"
#include "memory/ram_buffer.hh"
#include "patch_play/patch_playloader.hh"
#include "reboot.hh"
#include "util/monotonic_allocator.hh"
#include "util/poll_event.hh"
#include <algorithm>

namespace MetaModule
{

struct FirmwareUpdateTab : SystemMenuTab {
	FirmwareUpdateTab(FileStorageProxy &patch_storage, PatchPlayLoader &patch_playloader)
		: file_storage{patch_storage}
		, patch_playloader{patch_playloader}
		, tabs(lv_tabview_get_tab_btns(ui_SystemMenuTabView))
		, updater{patch_storage} {

		lv_hide(ui_SystemMenuUpdateFWBut);
		lv_obj_add_event_cb(ui_SystemMenuUpdateFWBut, updatebut_cb, LV_EVENT_CLICKED, this);
	}

	void prepare_focus(lv_group_t *group) override {
		this->group = group;

		state = State::Idle;
		manifest_parsed = false;
		manifest_filename.clear();
		lv_hide(ui_FWUpdateSpinner);
		display_file_not_found();

		confirm_popup.init(ui_SystemMenu, group);
		lv_label_set_text(ui_SystemMenuUpdateLog, "");
		lv_hide(ui_SystemMenUpdateProgressBar);
	}

	// Returns true if this pages uses the back event
	bool consume_back_event() override {
		if (confirm_popup.is_visible()) {
			confirm_popup.hide();
			return true;
		}
		if (is_busy())
			return true; //Consume back event: un-interruptable operation in progress
		else
			return false;
	}

	bool is_busy() override {
		return state != State::Idle && state != State::Failed;
	}

	void update() override {
		switch (state) {

			case State::Idle: {
				if (!confirm_popup.is_visible()) {
					media_poll.poll(lv_tick_get(), [this] {
						pr_trace("\nA7: send message request_firmware_file\n");
						if (file_storage.request_find_firmware_file())
							state = State::Scanning;
					});
				}
			} break;

			case State::Scanning: {
				auto message = file_storage.get_message();

				if (message.message_type == FileStorageProxy::FirmwareFileFound) {
					pr_trace("A7: Message received: manifest file found: %.255s\n", message.filename.data());
					std::string new_filename{message.filename.data()};
					if (new_filename.empty()) {
						pr_trace("Filename empty, skipping\n");
						manifest_parsed = false;
						manifest_filename.clear();
						display_file_not_found();
						state = State::Idle;
					} else if (manifest_parsed && new_filename == manifest_filename &&
							   message.vol_id == manifest_file_vol && message.bytes_read == manifest_filesize)
					{
						state = State::Idle;
					} else {
						manifest_filename = new_filename;
						manifest_file_vol = message.vol_id;
						manifest_filesize = message.bytes_read;
						manifest_parsed = false;
						if (request_load_preview()) {
							state = State::LoadingPreview;
						} else {
							display_preview_failed("Cannot allocate buffer for manifest");
							state = State::Idle;
						}
					}

				} else if (message.message_type == FileStorageProxy::FirmwareFileNotFound) {
					pr_trace("A7: Message received: no manifest file found\n");
					manifest_parsed = false;
					manifest_filename.clear();
					display_file_not_found();
					state = State::Idle;
				}

			} break;

			case State::LoadingPreview: {
				auto message = file_storage.get_message();

				if (message.message_type == FileStorageProxy::LoadFileOK) {
					ManifestParser parser;
					if (auto parsed = parser.parse(preview_buffer); parsed) {
						preview_manifest = *parsed;
						manifest_parsed = true;
						display_manifest_found();
					} else {
						display_preview_failed("Manifest file is invalid");
					}
					state = State::Idle;

				} else if (message.message_type == FileStorageProxy::LoadFileFailed) {
					display_preview_failed("Failed to read manifest file");
					state = State::Idle;
				}

			} break;

			case State::Updating: {
				// Prevent screen saver:
				lv_disp_trig_activity(nullptr);

				auto status = updater.process();

				if (status.state != FirmwareUpdaterProxy::Error && status.message.length())
					append_log_message(status.message);

				if (status.state == FirmwareUpdaterProxy::Error) {
					display_update_failed(status.message);
					state = State::Failed;

				} else if (status.state == FirmwareUpdaterProxy::LoadingUpdateFiles) {
					display_loading_files();

				} else if (status.state == FirmwareUpdaterProxy::Verifying) {
					display_progress(
						"Checking target memory checksum", status.name, status.file_size, status.bytes_completed);

				} else if (status.state == FirmwareUpdaterProxy::Writing) {
					display_progress("Writing to memory", status.name, status.file_size, status.bytes_completed);

				} else if (status.state == FirmwareUpdaterProxy::Success) {
					display_success();
					state = State::Success;
				}
			} break;

			case State::Success: {
				reboot_system();
			} break;

			case State::Failed: {
			} break;
		}
	}

private:
	static void updatebut_cb(lv_event_t *event) {
		auto page = static_cast<FirmwareUpdateTab *>(event->user_data);
		if (!page)
			return;

		if (event->code == LV_EVENT_CLICKED) {
			page->confirm_popup.show(
				[page](bool ok) {
					if (ok) {
						page->start_fw_update();
					}
				},
				"This will take a few minutes and cannot be interrupted. \n"
				"You must keep the unit powered on for the entire procedure.",
				"Update");
		}
	}

	void start_fw_update() {
		patch_playloader.stop_audio();
		// Pause long enough for audio to stop. TODO: query patch_playloader
		auto time = lv_tick_get();
		while ((lv_tick_get() - time) < 100)
			;

		if (!updater.start(manifest_filename, manifest_file_vol, manifest_filesize)) {
			display_update_failed("Could not load manifest file\n");
			state = State::Failed;
		} else {
			display_reading_manifest();
		}
	}

	void display_reading_manifest() {
		lv_label_set_text_fmt(ui_SystemMenuUpdateMessage,
							  "Reading manifest file %s (%u kB)... Please wait\n",
							  manifest_filename.data(),
							  int(manifest_filesize / 1024));
		lv_show(ui_FWUpdateSpinner);
		lv_hide(ui_SystemMenUpdateProgressBar);
		lv_hide(ui_SystemMenuUpdateFWBut);
		state = State::Updating;
	}

	void display_loading_files() {
		lv_label_set_text_fmt(ui_SystemMenuUpdateMessage, "Loading update files... Please wait\n");

		lv_show(ui_FWUpdateSpinner);
		lv_hide(ui_SystemMenUpdateProgressBar);
		lv_hide(ui_SystemMenuUpdateFWBut);
	}

	void display_manifest_found() {
		lv_obj_set_style_text_color(ui_SystemMenuUpdateMessage, lv_palette_lighten(LV_PALETTE_GREEN, 1), LV_PART_MAIN);
		lv_label_set_text_fmt(ui_SystemMenuUpdateMessage,
							  "Update found on %s\nVersion %u.%u.%u\nIncludes: %s",
							  manifest_file_vol == Volume::USB ? "USB" : "SD card",
							  (unsigned)preview_manifest.fw_version.major,
							  (unsigned)preview_manifest.fw_version.minor,
							  (unsigned)preview_manifest.fw_version.revision,
							  build_file_types_string().c_str());

		if (lv_obj_has_flag(ui_SystemMenuUpdateFWBut, LV_OBJ_FLAG_HIDDEN)) {
			lv_show(ui_SystemMenuUpdateFWBut);
			lv_group_set_editing(group, false);
			lv_group_add_obj(group, ui_SystemMenuUpdateFWBut);
			lv_group_focus_obj(ui_SystemMenuUpdateFWBut);
		}
	}

	void display_file_not_found() {
		lv_label_set_text(ui_SystemMenuUpdateMessage,
						  "Insert an SD card or USB drive containing a firmware update file.");
		lv_obj_set_style_text_color(ui_SystemMenuUpdateMessage, lv_palette_lighten(LV_PALETTE_RED, 1), LV_PART_MAIN);
		lv_hide(ui_SystemMenuUpdateFWBut);
		lv_group_focus_obj(tabs);
		lv_group_set_editing(group, true);
	}

	void display_preview_failed(std::string_view reason) {
		lv_obj_set_style_text_color(ui_SystemMenuUpdateMessage, lv_palette_lighten(LV_PALETTE_RED, 1), LV_PART_MAIN);
		lv_label_set_text_fmt(ui_SystemMenuUpdateMessage,
							  "Firmware update file found on %s: %s\n%.*s",
							  manifest_file_vol == Volume::USB ? "USB" : "SD",
							  manifest_filename.c_str(),
							  (int)reason.size(),
							  reason.data());
		lv_hide(ui_SystemMenuUpdateFWBut);
		lv_group_focus_obj(tabs);
		lv_group_set_editing(group, true);
	}

	bool request_load_preview() {
		preview_allocator.reset();
		auto buffer_ptr = preview_allocator.allocate(manifest_filesize);
		if (!buffer_ptr)
			return false;
		preview_buffer = std::span<char>{(char *)buffer_ptr, manifest_filesize};
		return file_storage.request_load_file(manifest_filename, manifest_file_vol, preview_buffer);
	}

	static std::string_view friendly_name(std::string_view raw) {
		if (raw == "FSBL1" || raw == "FSBL2")
			return "Bootloader";
		if (raw == "DFU")
			return "Bootloader";
		return raw;
	}

	std::string build_file_types_string() const {
		std::vector<std::string_view> seen;
		std::string result;
		for (const auto &file : preview_manifest.files) {
			auto name = friendly_name(file.name);
			if (name.empty())
				continue;
			if (std::find(seen.begin(), seen.end(), name) != seen.end())
				continue;
			seen.push_back(name);
			if (!result.empty())
				result += ", ";
			result.append(name);
		}
		return result;
	}

	void display_ram_loaded() {
		lv_obj_set_style_text_color(ui_SystemMenuUpdateMessage, lv_palette_lighten(LV_PALETTE_GREEN, 1), LV_PART_MAIN);
		lv_label_set_text(ui_SystemMenuUpdateMessage,
						  "Writing to Flash. DO NOT POWER DOWN. This may take several minutes");
	}

	void display_update_failed(std::string_view message) {
		lv_obj_set_style_text_color(ui_SystemMenuUpdateMessage, lv_palette_lighten(LV_PALETTE_RED, 1), LV_PART_MAIN);
		lv_label_set_text_fmt(
			ui_SystemMenuUpdateMessage, "Updating firmware failed!\n%.*s", (int)message.length(), message.data());
		lv_hide(ui_FWUpdateSpinner);
		lv_hide(ui_SystemMenUpdateProgressBar);
	}

	void append_log_message(std::string_view message) {
		std::string log = lv_label_get_text(ui_SystemMenuUpdateLog);
		lv_label_set_text_fmt(ui_SystemMenuUpdateLog, "%s\n%.*s", log.c_str(), (int)message.length(), message.data());
		lv_hide(ui_FWUpdateSpinner);
		lv_hide(ui_SystemMenUpdateProgressBar);
	}

	void display_success() {
		lv_obj_set_style_text_color(ui_SystemMenuUpdateMessage, lv_palette_lighten(LV_PALETTE_GREEN, 1), LV_PART_MAIN);
		lv_label_set_text(ui_SystemMenuUpdateMessage, "Success! Firmware has been updated. Power off and back on now");

		lv_hide(ui_FWUpdateSpinner);
		lv_hide(ui_SystemMenUpdateProgressBar);
	}

	void display_progress(std::string_view message, std::string file_name, int file_size, int bytes_completed) {
		if (file_size > 0 && bytes_completed < file_size) {
			lv_label_set_text_fmt(ui_SystemMenuUpdateMessage,
								  "%.*s: %.*s\n%u of %u kB\nDO NOT POWER OFF",
								  (int)file_name.size(),
								  file_name.data(),
								  (int)message.size(),
								  message.data(),
								  unsigned((bytes_completed) / 1024),
								  unsigned(file_size / 1024));

			int percent = 100 * (bytes_completed) / file_size;
			lv_hide(ui_FWUpdateSpinner);
			lv_show(ui_SystemMenUpdateProgressBar);
			lv_bar_set_value(ui_SystemMenUpdateProgressBar, percent, LV_ANIM_ON);
		} else {
			lv_show(ui_FWUpdateSpinner);
			lv_hide(ui_SystemMenUpdateProgressBar);
			lv_label_set_text_fmt(ui_SystemMenuUpdateMessage,
								  "%.*s: %.*s\nDO NOT POWER OFF",
								  (int)file_name.size(),
								  file_name.data(),
								  (int)message.size(),
								  message.data());
		}
	}

	FileStorageProxy &file_storage;
	PatchPlayLoader &patch_playloader;

	lv_group_t *group = nullptr;
	lv_obj_t *tabs = nullptr;

	ConfirmPopup confirm_popup;

	std::string manifest_filename = "";
	Volume manifest_file_vol = Volume::USB;

	uint32_t manifest_filesize = 0;

	MonotonicAllocator preview_allocator{get_ram_buffer()};
	std::span<char> preview_buffer;
	UpdateManifest preview_manifest;
	bool manifest_parsed = false;

	FirmwareUpdaterProxy updater;

	PollEvent<uint32_t> media_poll{2000};

	enum class State { Idle, Scanning, LoadingPreview, Updating, Failed, Success } state = State::Idle;
};
} // namespace MetaModule
