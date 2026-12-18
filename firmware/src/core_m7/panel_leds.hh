#pragma once
#include "conf/i2c_conf.hh"
#include "conf/led_driver_conf.hh"
#include "core_intercom/shared_index.hh"
#include "core_m33/expander_controls.hh"
#include "drivers/lp5024_registers.hh"
#include "drivers/stm32xx.h"
#include <array>
#include <cstdint>
#include <cstdio>

namespace MetaModule
{

// The button LEDs, on the two LP5018s (conf/led_driver_conf.hh): the GUI (A53s) leaves their colors in the shared
// index (prox/button_led.hh), and the main loop sends the ones that changed. They're on the control expanders' I2C3,
// so the writes go in between the expanders' reads (ExpanderControls::queue_write()).
//
// Each chip's LEDs are its outputs from OUT0 on, so one write sets all of a chip's colors. Every RefreshMs, both chips'
// setup and colors are sent again, in case a write was lost or a chip reset.
class PanelLeds {
public:
	// Main loop (its first call sets up the LED drivers)
	void process(ExpanderControls &expanders) {
		if (gave_up)
			return;

		// Give up if they never answer
		if (expanders.ok_writes() != ok_writes) {
			ok_writes = expanders.ok_writes();
			failed_writes = expanders.failed_writes();
		} else if (expanders.failed_writes() - failed_writes >= MaxFailedWrites) {
			printf("Button LEDs: the LED drivers (I2C3, 0x%02x and 0x%02x) don't answer: giving up on them\n",
				   ButtonLEDs::LedChipAddr7bit[0],
				   ButtonLEDs::LedChipAddr7bit[1]);
			gave_up = true;
			return;
		}

		auto now = HAL_GetTick();
		if (now - last_poll_tm < PollMs)
			return;
		last_poll_tm = now;

		bool refresh = (now - last_refresh_tm >= RefreshMs);
		if (refresh)
			last_refresh_tm = now;

		for (unsigned chip = 0; chip < NumChips; chip++) {
			auto outputs = chip_outputs(chip);
			bool changed = outputs != sent[chip];
			if (!changed && !refresh)
				continue;

			auto addr = ButtonLEDs::LedChipAddr7bit[chip];
			bool queued = true;
			if (refresh) {
				queued &= queue(expanders, addr, mdrivlib::LP5024::DeviceConfig0::Address, ChipEnable);
				queued &= queue(expanders, addr, mdrivlib::LP5024::DeviceConfig1::Address, Config1);
			}
			queued &= expanders.queue_write(Bus, addr, mdrivlib::LP5024::Out0Brightness::Address, outputs);

			// If the queue was full, try again next time
			if (queued)
				sent[chip] = outputs;
		}
	}

private:
	static constexpr unsigned NumChips = 2;
	static constexpr unsigned LedsPerChip = 5;
	static constexpr unsigned NumOutputs = LedsPerChip * 3;
	using ChipOutputs = std::array<uint8_t, NumOutputs>;

	static constexpr uint32_t PollMs = 5;
	static constexpr uint32_t RefreshMs = 1000;
	static constexpr uint32_t MaxFailedWrites = 50;

	// The LED drivers are on the control expanders' I2C3 (ControlsB): see led_i2c_conf
	static constexpr auto Bus = Controls::ExpanderConf::Bus::ControlsB;

	// As mdrivlib's LP5024::Device::init(): enabled, log scale, auto-increment, PWM dithering
	static constexpr uint8_t ChipEnable = 1 << 6;
	static constexpr uint8_t Config1 = (1 << 2) | (1 << 3) | (1 << 5);

	static_assert(ButtonLEDs::ButtonLeds.size() == SharedIndex::NumButtonLeds);
	static_assert(ExpanderControls::MaxWriteBytes >= NumOutputs);

	static bool queue(ExpanderControls &expanders, uint8_t addr, uint8_t reg, uint8_t value) {
		return expanders.queue_write(Bus, addr, reg, std::span<const uint8_t>{&value, 1});
	}

	// The chip's outputs OUT0... for the colors in the shared index
	static ChipOutputs chip_outputs(unsigned chip) {
		ChipOutputs outputs{};
		auto &leds = shared_index().button_leds;
		for (unsigned i = 0; i < ButtonLEDs::ButtonLeds.size(); i++) {
			auto [led_chip, rgb_led_id] = ButtonLEDs::ButtonLeds[i];
			if (led_chip != chip || rgb_led_id >= LedsPerChip)
				continue;
			auto out = ButtonLEDs::rgb_to_outputs(leds[i][0], leds[i][1], leds[i][2]);
			std::copy(out.begin(), out.end(), outputs.begin() + rgb_led_id * 3);
		}
		return outputs;
	}

	std::array<ChipOutputs, NumChips> sent{};
	uint32_t last_poll_tm = 0;
	uint32_t last_refresh_tm = 0 - RefreshMs; // refresh on the first poll
	bool gave_up = false;
	// Failed writes since the last one that worked
	uint32_t ok_writes = 0;
	uint32_t failed_writes = 0;
};

} // namespace MetaModule
