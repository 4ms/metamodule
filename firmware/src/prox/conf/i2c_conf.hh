#pragma once
#include "drivers/i2c_config_struct.hh"
#include "fsl_iomuxc.h"

namespace MetaModule
{

#ifdef PROX_EVK
// The codec: I2C3 (on the EVK: J1003, see README.md)
const mdrivlib::I2CConfig codec_jack_i2c_conf = {
	.I2Cx = 3,
	.SCL = {.pad = {IOMUXC_I2C3_SCL_I2C3_SCL}},
	.SDA = {.pad = {IOMUXC_I2C3_SDA_I2C3_SDA}},
	.speed_hz = 100'000,
	.priority1 = 2,
	.priority2 = 1,
};

// Not on the EVK: placeholders (I2C2 and I2C4 pads, not wired to anything on the EVK's expansion header)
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

#else
// p1, through the SOM adapter (firmware/imx8mn-bringup/ref/imx8mn-adaptor). As on the pro, but the i.MX8MN has four
// I2Cs to the pro's six.

// I2C4, on the ECSPI2_MISO (SCL) and ECSPI2_SS0 (SDA) pads (3.3V, no level shifter): the jack board's codec (0x44)
// and jack sense expander (0x20), and the FUSB302 (0x22). Shared by the A53s (codec) and the M7 (jack sense, USB-C).
const mdrivlib::I2CConfig codec_jack_i2c_conf = {
	.I2Cx = 4,
	.SCL = {.pad = {IOMUXC_ECSPI2_MISO_I2C4_SCL}},
	.SDA = {.pad = {IOMUXC_ECSPI2_SS0_I2C4_SDA}},
	.speed_hz = 100'000,
	.priority1 = 2,
	.priority2 = 1,
	.SCL_gpio = {mdrivlib::GPIO::_5, mdrivlib::PinNum::_12, {IOMUXC_ECSPI2_MISO_GPIO5_IO12}},
	.SDA_gpio = {mdrivlib::GPIO::_5, mdrivlib::PinNum::_13, {IOMUXC_ECSPI2_SS0_GPIO5_IO13}},
};

// I2C2 (through a PCA9306 to 3.3V): control expanders U1210 (0x21) and U1211 (0x22).
// The p1 must be without MP2's I2C2 bodge (SCL and SDA swapped: src/pro/conf/i2c_conf.hh): the adapter follows p1's
// original nets, and I2C2's pins can't be swapped on the i.MX8MN.
const mdrivlib::I2CConfig controls_a_i2c_conf = {
	.I2Cx = 2,
	.SCL = {.pad = {IOMUXC_I2C2_SCL_I2C2_SCL}},
	.SDA = {.pad = {IOMUXC_I2C2_SDA_I2C2_SDA}},
	.speed_hz = 400'000,
	.priority1 = 2,
	.priority2 = 2,
	.SCL_gpio = {mdrivlib::GPIO::_5, mdrivlib::PinNum::_16, {IOMUXC_I2C2_SCL_GPIO5_IO16}},
	.SDA_gpio = {mdrivlib::GPIO::_5, mdrivlib::PinNum::_17, {IOMUXC_I2C2_SDA_GPIO5_IO17}},
};

// I2C3 (through a PCA9306 to 3.3V): control expanders U1213 (0x23) and U1209 (0x24), and (by the adapter's JP1/JP2,
// default) the LED drivers' bus, the pro's I2C6
const mdrivlib::I2CConfig controls_b_i2c_conf = {
	.I2Cx = 3,
	.SCL = {.pad = {IOMUXC_I2C3_SCL_I2C3_SCL}},
	.SDA = {.pad = {IOMUXC_I2C3_SDA_I2C3_SDA}},
	.speed_hz = 400'000,
	.priority1 = 2,
	.priority2 = 2,
	.SCL_gpio = {mdrivlib::GPIO::_5, mdrivlib::PinNum::_18, {IOMUXC_I2C3_SCL_GPIO5_IO18}},
	.SDA_gpio = {mdrivlib::GPIO::_5, mdrivlib::PinNum::_19, {IOMUXC_I2C3_SDA_GPIO5_IO19}},
};
#endif

// The LED drivers (conf/led_driver_conf.hh): on the pro they have their own bus (I2C6). On prox, controls B's.
inline const mdrivlib::I2CConfig &led_i2c_conf = controls_b_i2c_conf;

} // namespace MetaModule
