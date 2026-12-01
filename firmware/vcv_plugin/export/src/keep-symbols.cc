// These must be inluded so the symbols are not dropped by the linker:
// VCV:
#include "app/ModuleLightWidget.hpp"
#include "app/ModuleWidget.hpp"
#include "app/SvgSlider.hpp"
#include "app/SvgSwitch.hpp"
#include "dsp/block_resampler.hh"
#include "dsp/stream_resampler.hh"
#include "graphics/waveform_display.hh"
#include "history.hpp"
#include "random.hpp"
#include "string.hpp"
#include "ui/ChoiceButton.hpp"
#include "ui/List.hpp"
#include "ui/OptionButton.hpp"
#include "widget/TransformWidget.hpp"

#include "CoreModules/async_thread.hh"
#include "CoreModules/context_menu.hh"
#include "dirent.h"
#include "jansson.h"
#include "metamodule-plugin-sdk/core-interface/audio/settings.hh"
#include "metamodule-plugin-sdk/core-interface/gui/notification.hh"
#include "metamodule-plugin-sdk/core-interface/patch/patch_file.hh"
#include "metamodule-plugin-sdk/core-interface/system/memory.hh"
#include "metamodule-plugin-sdk/core-interface/system/random.hh"
#include "metamodule-plugin-sdk/core-interface/system/time.hh"
#include "metamodule-plugin-sdk/core-interface/system/usb.hh"
#include "metamodule-plugin-sdk/core-interface/wav/wav_file_stream.hh"
#include "pffft.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <memory>
#include <random>
#include <unordered_map>

#include "midi/midi_in.hh"
#include "midi/midi_out.hh"

#include "CoreModules/moduleFactory.hh"

namespace MetaModule
{
bool register_module(std::string_view brand_name,
					 std::string_view typeslug,
					 ModuleFactory::CreateModuleFunc funcCreate,
					 ModuleInfoView const &info,
					 std::string_view faceplate_filename);
}

extern "C" __attribute__((optimize("-O0"))) void _empty_func_stub() {
}

// Define std::random so plugins can use it
// namespace std
// {
// random_device::result_type random_device::_M_getval() {
// 	return rack::random::get<random_device::result_type>();
// }

// void random_device::_M_init(std::__cxx11::basic_string<char, std::char_traits<char>, std::allocator<char>> const &) {
// }
// } // namespace std

extern "C" int gettimeofday(struct timeval *tp, struct timezone *tzp);
extern "C" void __cxa_pure_virtual();
extern "C" void *memalign(size_t align, size_t nbytes);
#if !defined(CORE_CA35) && !defined(CORE_CA53)
extern "C" uintptr_t mm_host_find_exidx(uintptr_t pc, int *nrec);
#endif

void __attribute__((optimize("-O0"))) keep_symbols() {
	{
		auto x = &calloc;
		(void)x;
	}

#if !defined(CORE_CA35) && !defined(CORE_CA53)
	{
		// Exported so SDK >= 2.3 plugins can route their unwinder to the
		// host exidx registry; nothing in firmware calls it by name
		auto x = &mm_host_find_exidx;
		(void)x;
	}
#endif

	{
		auto x = &memalign;
		(void)x;
	}

	{
		auto x = &__cxa_pure_virtual;
		(void)x;
	}

	{
		auto x = &gettimeofday;
		(void)x;
	}

	{
		auto x = &clock;
		(void)x;
	}

	// provides vtable for Quantity
	rack::Quantity q;
	rack::engine::LightInfo li;
}

void keep_async() {
	MetaModule::AsyncThread a{nullptr};
	a.start();
	a.start([]() {});
	a.run_once();
	a.stop();
	MetaModule::AsyncThread b{nullptr, []() {
							  }};
}

void __attribute__((optimize("-O0"))) keep_math(float x) {
	[[maybe_unused]] auto y = log1pl(x);
	[[maybe_unused]] auto z = expm1l(y);
}

void __attribute__((optimize("-O0"))) keep_register_module() {
	auto addr = &MetaModule::register_module;
	printf("%p\n", addr);
}

void __attribute__((optimize("-O0"))) keep_register_context_menu() {
	static bool (*addr)(std::string_view, std::string_view, MetaModule::ContextMenuHandlers) =
		&MetaModule::register_context_menu;
	printf("%p\n", addr);
}

void keep_rack_widgets() {
	{
		rack::app::LightWidget x;
		printf("%p\n", &x);
	}
	{
		rack::ui::List x{};
		printf("%p\n", &x);
	}
	{
		rack::ui::OptionButton x{};
		printf("%p\n", &x);
	}
	{
		rack::ui::ChoiceButton x{};
		printf("%p\n", &x);
	}
}

void keep_dirent() {
	auto d = opendir(".");
	auto e = readdir(d);
	closedir(d);
	alphasort({}, {});
	[[maybe_unused]] auto x = dirfd({});
	[[maybe_unused]] auto x2 = fdopendir(0);
	[[maybe_unused]] auto x3 = readdir_r(d, e, {});
	rewinddir(d);
	[[maybe_unused]] auto x4 = scandir({}, {}, {}, {});
	seekdir(d, 0);
	telldir(d);
}

void __attribute__((optimize("-O0"))) keep_coreproc() {
	MetaModule::StreamResampler res{2};
	MetaModule::BlockResampler res2{2};
	MetaModule::StreamingWaveformDisplay disp{1, 1};
	[[maybe_unused]] MetaModule::WavFileStream stream{8};

	[[maybe_unused]] auto x1 = MetaModule::System::hardware_random();
	[[maybe_unused]] auto x2 = MetaModule::System::random();
	[[maybe_unused]] auto x3 = MetaModule::System::total_memory();
	[[maybe_unused]] auto x4 = MetaModule::System::free_memory();
	[[maybe_unused]] auto x5 = MetaModule::System::get_ticks();

	[[maybe_unused]] auto x6 = MetaModule::Audio::get_block_size();
	MetaModule::Patch::mark_patch_modified();
	MetaModule::Gui::notify_user("", 0);

	[[maybe_unused]] auto x7 = MetaModule::System::get_usb_connection_status();
	[[maybe_unused]] auto x7a = MetaModule::System::get_usb_device_name();
	[[maybe_unused]] auto x8 = MetaModule::System::get_usb_midi_in_jack_info(0);
	[[maybe_unused]] auto x9 = MetaModule::System::get_usb_midi_out_jack_info(0);
	[[maybe_unused]] auto x9a = MetaModule::System::get_usb_midi_rx_cable(0);
	[[maybe_unused]] auto x9b = MetaModule::System::get_usb_midi_tx_cable(0);

	MetaModule::MidiInput midi_in;
	MetaModule::MidiMessage msg{};
	[[maybe_unused]] auto x10 = midi_in.pop_message();
	[[maybe_unused]] auto x11 = midi_in.pop_message(&msg);

	MetaModule::MidiOutput midi_out;
	midi_out.push_message(msg);
	[[maybe_unused]] auto x12 = midi_out.is_queue_full();
}
