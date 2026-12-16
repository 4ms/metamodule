#pragma once
#include "conf/p1_pins.hh"
#include "drivers/pin.hh"

namespace MetaModule
{

// p1: puts every pad that goes to p1 (through the SOM adapter: conf/p1_pins.hh) into a known state, before anything
// else uses them. U-Boot (the EVK's, on the SOM's eMMC) sets up some of them for the EVK: e.g. the ENET pads as the
// Ethernet MAC's, which on p1 are the encoders, buttons, USB_5V_ENABLE and the ESP32's pins.
// Call on core 0, before starting the M7. The drivers set up their own pins again as they start (the codec, I2C, the
// SD card, and later the controls, the FUSB302, the display).
inline void init_board_pads() {
#ifndef PROX_EVK
	using namespace mdrivlib;
	using namespace P1Pins;

	// (The level is set before the pad becomes an output, so it doesn't glitch)
	auto output = [](PinDef def, bool high) {
		Pin pin{def, PinMode::Input};
		pin.set_to(high);
		pin.init(PinMode::Output);
	};
	auto input = [](PinDef def, PinPull pull) {
		Pin pin{def, PinMode::Input, pull};
	};

	// Outputs, off
	output(Usb5VEnable, false);		// don't source 5V on USB-C's VBUS
	output(HpShutdown, true);		// headphone amp off
	output(ScreenReset, false);		// panel held in reset (no panel driver yet)
	output(ScreenLedEnable, false); // backlight off
	output(CodecReset, false);		// codec held in reset until its driver starts it

	// Open-drain interrupts (active low), encoders and buttons (to ground), headphone sense: pull-ups
	for (auto def : {GpioInt0, GpioInt1, GpioInt2, GpioInt3, JackBoardInt, FusbInt})
		input(def, PinPull::Up);
	for (auto def : {CtlEncA, CtlEncB, CtlEncBut, NavEncA, NavEncB, NavEncBut, BackBut, HpSense})
		input(def, PinPull::Up);

	// Gate inputs: the jacks drive them, with 100k pull-downs (a pull-up here would win, and read high unpatched)
	for (auto def : {GateIn1, GateIn2})
		input(def, PinPull::None);

	// The ESP32's enable and boot pins: released (p1 pulls them up: the ESP32 runs its firmware), and its GPIOs
	for (auto def : {EspEnable, EspBoot, EspGpio8, EspGpio10, EspGpio11})
		input(def, PinPull::None);
#endif
}

} // namespace MetaModule
