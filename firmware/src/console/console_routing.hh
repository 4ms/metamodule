#pragma once
#if defined(IMX8MN)
#include "core_intercom/shared_index.hh"
#endif

namespace MetaModule::ConsoleRouting
{

#if defined(IMX8MN)
// prox: the M7 runs the USB console (usb_serial_device.cc), and the A53s send the console buffers to the UART
// (core_a53/console_drain.hh), so they share the flag (in SharedIndex)
struct SharedFlag {
	operator bool() const {
		return shared_index().usb_console_active;
	}
	SharedFlag &operator=(bool active) {
		shared_index().usb_console_active = active;
		return *this;
	}
};
inline SharedFlag usb_console_active;
#else
// Included in main_m4.cc and usb_serial_device.cc
// TODO: share this in a different way, can main_m4 get it from usb_serial_device?
inline bool usb_console_active = false;
#endif

} // namespace MetaModule::ConsoleRouting
