#pragma once
#include "drivers/i2c_config_struct.hh"
#include "fsl_iomuxc.h"

namespace MetaModule
{

// The codec (and on p1, the FUSB302 and the jack sense expander): I2C3 (on the EVK: J1003, see README.md)
const mdrivlib::I2CConfig codec_jack_i2c_conf = {
	.I2Cx = 3,
	.SCL = {.pad = {IOMUXC_I2C3_SCL_I2C3_SCL}},
	.SDA = {.pad = {IOMUXC_I2C3_SDA_I2C3_SDA}},
	.speed_hz = 100'000,
	.priority1 = 2,
	.priority2 = 1,
};

// The controls' TCA9555 expanders (conf/control_expander_conf.hh), on two buses as on the pro.
// TODO(p1): which i.MX8MN I2Cs and pads. These are placeholders (I2C2 and I2C4 pads, not wired to anything on
// the EVK's expansion header).
const mdrivlib::I2CConfig controls_a_i2c_conf = {
	.I2Cx = 2,
	.SCL = {.pad = {IOMUXC_I2C2_SCL_I2C2_SCL}},
	.SDA = {.pad = {IOMUXC_I2C2_SDA_I2C2_SDA}},
	.speed_hz = 400'000,
	.priority1 = 2,
	.priority2 = 2,
};

const mdrivlib::I2CConfig controls_b_i2c_conf = {
	.I2Cx = 4,
	.SCL = {.pad = {IOMUXC_I2C4_SCL_I2C4_SCL}},
	.SDA = {.pad = {IOMUXC_I2C4_SDA_I2C4_SDA}},
	.speed_hz = 400'000,
	.priority1 = 2,
	.priority2 = 2,
};

// The LED drivers (conf/led_driver_conf.hh). TODO(p1): on the pro they have their own bus (I2C6); the i.MX8MN
// has four. Placeholder: shares controls B.
inline const mdrivlib::I2CConfig &led_i2c_conf = controls_b_i2c_conf;

} // namespace MetaModule
