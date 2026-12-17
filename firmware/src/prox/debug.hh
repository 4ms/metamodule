#pragma once

// Debug pins. None on prox yet (TODO: the SOM adapter's J8 has two spare GPIOs: P1Pins::Debug0 and Debug1).

struct Debug {
	struct NoPin {
		static void high() {
		}
		static void low() {
		}
	};

	using Pin0 = NoPin;
	using Pin1 = NoPin;
	using Pin2 = NoPin;
	using Pin3 = NoPin;
	using Pin4 = NoPin;
	using Pin5 = NoPin;
	using Pin6 = NoPin;
	using Pin7 = NoPin;

	using green_LED1 = NoPin;
	using blue_LED1 = NoPin;
	using red_LED1 = NoPin;
};

template<unsigned PinN>
struct DebugN {
	using Pin = Debug::NoPin;
};

#ifndef __clang__
#define GCC_OPTIMIZE_OFF __attribute__((optimize("-O0")))
#else
#define GCC_OPTIMIZE_OFF
#endif
