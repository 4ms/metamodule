#pragma once
#include "audio_stream.hh"
#include "frame.hh"
#include "fs/fatfs/ramdisk_ops.hh"
#include "gui/elements/screensaver.hh"
#include "gui/notify/queue.hh"
#include "gui/pages/page_manager.hh"
#include "internal_interface/plugin_app_if_internal.hh"
#include "internal_interface/plugin_app_interface.hh"
#include "internal_plugin_manager.hh"
#include "lv_port_indev.h"
#include "midi/midi_sync.hh"
#include "patch_file/file_storage_proxy.hh"

namespace MetaModule
{

class Ui {

	RotaryEncoderKeys keys{
		.turn_cw = {SDLK_RIGHT},
		.turn_ccw = {SDLK_LEFT},
		.click = {SDLK_DOWN, SDLK_RETURN, SDLK_KP_ENTER},
		.aux_button = {SDLK_UP, SDLK_BACKSPACE},
		.quit = {SDLK_ESCAPE},
		.param_inc = {']'},
		.param_dec = {'['},
		.param_fine_toggle = {'\\'},
		.prev_knobset = {','},
		.next_knobset = {'.'},
		.function_buttons = {SDLK_F1, SDLK_F2, SDLK_F3, SDLK_F4, SDLK_F5, SDLK_F6, SDLK_F7, SDLK_F8},
		.ctl_cw = {'='},
		.ctl_ccw = {'-'},
		.ctl_click = {'0'},
	};

public:
	Ui(std::string_view sdcard_path,
	   std::string_view flash_path,
	   std::string_view asset_path,
	   size_t block_size,
	   SimMidi &midi);

	bool update();
	void play_patch(std::span<Frame> buffer);
	void set_audio_fullscale(float volts_peak);

	// Load a patch and start viewing/playing it (used for headless screenshots).
	void load_patch(std::string_view patch_name, Volume vol);
	// Jump directly to a page by id (used for headless screenshots).
	// Pages that show a patch (patchview, moduleview, ...) get the loaded patch as their argument.
	void goto_page(PageId page_id, std::optional<unsigned> module_id = {});
	// Encoder key bindings, so headless tooling can synthesize matching SDL events.
	const RotaryEncoderKeys &input_keys() const {
		return keys;
	}

private:
	PatchDirList patch_dir_list;

	std::unique_ptr<RamDrive> ramdrive;
	RamDiskOps ramdisk_ops;
	FatFileIO ramdisk;
	SimulatorPatchStorage patch_storage;

	FileStorageComm patch_comm;
	FileStorageProxy file_storage_proxy;
	AssetFS asset_fs;

	// ThorVG has to be running before the built-in modules are registered:
	// the Rack adaptor uses it to get the size of each widget's SVG
	struct ThorvgInit {
		ThorvgInit();
	} thorvg_init;

	InternalPluginManager internal_plugin_manager;
	PluginManager plugin_manager;

	PatchPlayer patch_player;
	OpenPatchManager open_patches_manager;
	PatchPlayLoader patch_playloader{file_storage_proxy, open_patches_manager, patch_player};
	PatchModQueue patch_mod_queue;

	MidiSync midi_sync;

	UserSettings settings;
	Screensaver screensaver{settings.screensaver};

	NotificationQueue notify_queue;
	PageManager page_manager;
	ParamsMidiState params;
	MetaParams metaparams;
	SimMidi &sim_midi;
	AudioStream audio_stream{params, patch_player, patch_playloader, patch_mod_queue, sim_midi};
	LvglEncoderSimulatorDriver input_driver{keys};

	PluginAppInterface::Internal plugin_internal;
	PluginAppInterface plugin_interface;

	std::vector<StreamConfSim::Audio::AudioInFrame> in_buffer;
	std::vector<StreamConfSim::Audio::AudioOutFrame> out_buffer;

	std::array<char, 65536> raw_patch_data;

	uint32_t last_lvgl_task_tm = 0;
	uint32_t last_page_task_tm = 0;

	unsigned cur_outchan_left = 0;
	unsigned cur_outchan_right = 1;
	unsigned cur_inchan_left = 0;
	unsigned cur_inchan_right = 1;

	// float load_lpf = 0;
	// mdrivlib::CycleCounter load_measure;

	void lvgl_update_task();
	void page_update_task();
	void transfer_aux_button_events();
	void transfer_ext_button_events();
	void transfer_function_button_events();
	void transfer_params();
	void change_knobset();
	void update_channel_selections();
	void preload_plugins();
};

} // namespace MetaModule
