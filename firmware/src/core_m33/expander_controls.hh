#pragma once
#include "conf/control_expander_conf.hh"
#include "conf/i2c_conf.hh"
#include "drivers/i2c.hh"
#include "drivers/rotary_fsm.hh"
#include "util/debouncer.hh"
#include "util/lockfree_fifo_spsc.hh"
#include <array>
#include <atomic>
#include <span>

namespace MetaModule
{

// The knob encoders and buttons on the four TCA9555 control expanders (conf/control_expander_conf.hh),
// two on each of I2C2 and I2C3.
//
// update() runs from the frame interrupt (PanelControls::update()). Every TickFrames frames it
// calls tick(), which starts an interrupt-driven read of the next expander on each bus, and decodes
// the read it started last time. So each expander is read at about 1kHz, and the main loop being
// busy (e.g. a patch scan) doesn't drop encoder steps. (prox has no frame interrupt on its M7: it
// calls tick() from a 2kHz timer.)
//
// The buttons and encoder pushes are active low (the TCA9555's internal pull-ups), and debounced.
// A bus that keeps failing, or a read that never finishes, stops that bus until process() (main loop)
// resets it.
//
// Other chips on the buses (prox's LED drivers, on I2C3) get register writes in between the reads: queue_write().
class ExpanderControls {
public:
	static constexpr unsigned NumExpanders = Controls::Expanders.size();
	static constexpr unsigned NumEncoders = Controls::Encoders.size();
	static constexpr unsigned NumButtons = Controls::Buttons.size();

	// Main context: initializes the buses and checks that each expander answers
	void start();

	// Frame interrupt
	void update();

	// Every TickFrames frames (or from a timer, at 48kHz / TickFrames)
	void tick();

	// Main loop: resets a bus that stopped
	void process();

	static constexpr unsigned MaxWriteBytes = 16;
	// Main loop: queues a register write to another chip on a bus (7-bit address), which goes out between the reads.
	// Returns false if the queue is full, or it's too long.
	bool queue_write(Controls::ExpanderConf::Bus bus, uint8_t chip_addr, uint8_t reg, std::span<const uint8_t> data);

	// The queued writes that failed (they don't count as the bus failing), and that worked
	uint32_t failed_writes() const {
		return num_failed_writes.load(std::memory_order_relaxed);
	}
	uint32_t ok_writes() const {
		return num_ok_writes.load(std::memory_order_relaxed);
	}

	// Detents turned since start()
	int32_t encoder_position(unsigned enc) const {
		return enc_positions[enc];
	}

	// In Controls::Encoders order
	Toggler &encoder_button(unsigned enc) {
		return enc_buttons[enc];
	}

	// In Controls::Button order
	Toggler &button(unsigned but) {
		return buttons[but];
	}

	// Last raw reading (bit set = pin high)
	uint16_t reading(unsigned exp) const {
		return readings[exp];
	}

private:
	// 48 frames per ms at 48kHz: two reads per ms on each bus, alternating between its expanders
	static constexpr uint32_t TickFrames = 24;
	// Ticks a read can take before we give up on it (typical is less than one)
	static constexpr uint32_t TimeoutTicks = 20;
	// Failed reads in a row on a bus before it's reset
	static constexpr uint32_t ErrorsBeforeReset = 16;

	struct Write {
		uint8_t chip_addr;
		uint8_t reg;
		uint8_t len;
		std::array<uint8_t, MaxWriteBytes> data;
	};

	struct Bus {
		Bus(const mdrivlib::I2CConfig &conf, std::array<uint8_t, 2> exps)
			: conf{conf}
			, i2c{conf}
			, exps{exps} {
		}

		const mdrivlib::I2CConfig &conf;
		mdrivlib::I2CPeriph i2c;
		std::array<uint8_t, 2> exps; // indices into Controls::Expanders
		unsigned cur = 0;			 // index into exps
		bool in_flight = false;
		uint32_t ticks_in_flight = 0;
		uint32_t errors_in_a_row = 0;
		std::array<uint8_t, 2> rx{};
		// queue_write() (main loop) -> step()
		LockFreeFifoSpsc<Write, 16> writes;
		Write cur_write{};
		bool writing = false; // what's in flight is cur_write, not a read
		// Set by update() when the bus needs a reset, cleared by process() when it's done
		std::atomic<bool> stopped = false;
	};

	void step(Bus &bus);
	void stop(Bus &bus);
	void decode(unsigned exp, uint16_t reading);

	static_assert(Controls::Expanders[0].bus == Controls::ExpanderConf::Bus::ControlsA &&
				  Controls::Expanders[1].bus == Controls::ExpanderConf::Bus::ControlsA &&
				  Controls::Expanders[2].bus == Controls::ExpanderConf::Bus::ControlsB &&
				  Controls::Expanders[3].bus == Controls::ExpanderConf::Bus::ControlsB);

	std::array<Bus, 2> buses{{
		{controls_a_i2c_conf, {0, 1}},
		{controls_b_i2c_conf, {2, 3}},
	}};

	uint32_t frame_ctr = 0;
	bool started = false;
	std::atomic<uint32_t> num_failed_writes = 0;
	std::atomic<uint32_t> num_ok_writes = 0;

	std::array<volatile uint16_t, NumExpanders> readings{};

	std::array<mdrivlib::RotaryEncDetails::RotaryFSM<mdrivlib::RotaryFullStep>, NumEncoders> encoders{};
	std::array<volatile int32_t, NumEncoders> enc_positions{};
	std::array<Debouncer<>, NumEncoders> enc_buttons{};
	std::array<Debouncer<>, NumButtons> buttons{};
};

} // namespace MetaModule
