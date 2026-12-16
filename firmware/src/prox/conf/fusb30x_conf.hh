#pragma once
#include "conf/i2c_conf.hh"
#include "conf/p1_pins.hh"

namespace MetaModule
{
// The FUSB302 USB-C controller: on the codec's bus, as on the pro
inline const mdrivlib::I2CConfig &usb_i2c_conf = codec_jack_i2c_conf;

constexpr inline uint8_t FUSBDevAddr = 0x22 << 1; // FUSB302BMPX, shifted

// FUSB_INT (INT_N: level, open drain, active low) and USB_5V_ENABLE (TPS22919 load switch). Not on the EVK, whose
// USB-C port has its own PTN5110 TCPC.
constexpr inline mdrivlib::PinDef FUSBIntPinDef = P1Pins::FusbInt;
using FUSBIntPin = mdrivlib::FPin<FUSBIntPinDef, mdrivlib::PinMode::Input, mdrivlib::PinPolarity::Inverted>;
constexpr inline mdrivlib::PinDef Usb5VSrcEnablePin = P1Pins::Usb5VEnable;
} // namespace MetaModule
