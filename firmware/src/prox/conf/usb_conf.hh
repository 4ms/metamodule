#pragma once
#include "drivers/i2c_config_struct.hh"
#include "drivers/stm32xx.h"
#include "fsl_iomuxc.h"

namespace MetaModule
{
// The i.MX8MN's USB OTG1 controller (ChipIdea, with its own PHY): its interrupt (host and device), on the M7
constexpr inline IRQn_Type UsbIRQn = USB1_IRQn;

#ifdef PROX_EVK
// The EVK's USB-C port controller: a PTN5110 (TCPCI, U303 on the EVK's schematic), on I2C2 at 0x50. It switches VBUS
// (EN_SRC, EN_SNK) through the NX20P3483 (U306). (The p1 has an FUSB302 instead: conf/fusb30x_conf.hh)
const mdrivlib::I2CConfig usb_tcpc_i2c_conf = {
	.I2Cx = 2,
	.SCL = {.pad = {IOMUXC_I2C2_SCL_I2C2_SCL}},
	.SDA = {.pad = {IOMUXC_I2C2_SDA_I2C2_SDA}},
	.speed_hz = 400'000,
	.priority1 = 2,
	.priority2 = 1,
};
constexpr inline uint8_t UsbTcpcDevAddr = 0x50 << 1; // shifted
#endif
} // namespace MetaModule
