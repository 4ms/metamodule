#pragma once
#include "conf/codec_sai_conf.hh"
#include "conf/i2c_conf.hh"
#include "core_intercom/shared_i2c_lock.hh"
#include "drivers/codec_PCM3168.hh"
#include <cstdint>
#include <span>

namespace MetaModule
{

// As on the pro: the codec's I2C bus may be shared with the M7 (on p1: the FUSB302 and jack sense), so hold the
// bus while using it. The i.MX8MN codec driver uses I2C in init() and in the first start().
struct CodecPCM3168SharedI2C : mdrivlib::CodecPCM3168 {
	using CodecPCM3168::CodecPCM3168;

	Error init() {
		SharedI2CGuard lock;
		return CodecPCM3168::init();
	}

	void start() {
		if (is_configured())
			CodecPCM3168::start();
		else {
			SharedI2CGuard lock;
			CodecPCM3168::start();
		}
	}
};

using CodecT = CodecPCM3168SharedI2C;

struct Hardware {
	static inline mdrivlib::I2CPeriph i2c{codec_jack_i2c_conf};
	static inline CodecT codec{i2c, codec_sai_conf};

	// No audio expander port (same as the pro)
	struct NoAudioExpanderCodec {
		CodecT::Error init() {
			return CodecT::CODEC_I2C_ERR;
		}
		CodecT::Error change_samplerate_blocksize(uint32_t, uint32_t) {
			return CodecT::CODEC_NO_ERR;
		}
		template<typename T>
		void set_tx_buffer(std::span<T>, uint32_t) {
		}
		template<typename T>
		void set_rx_buffer(std::span<T>, uint32_t) {
		}
		void start() {
		}
		void stop() {
		}
	};
	static inline NoAudioExpanderCodec codec_ext;

	struct NoAudioExpanderMemory {
		bool read(uint8_t, std::span<uint8_t>) {
			return false;
		}
		bool write(auto, uint8_t = 0) {
			return false;
		}
	};
	static inline NoAudioExpanderMemory codec_ext_memory;
};

} // namespace MetaModule
