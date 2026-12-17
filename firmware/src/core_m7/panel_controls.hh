#pragma once
#include "core_m4/midi_controls.hh"
#include "drivers/i2c.hh"
#include "midi/midi_message.hh"
#include "panel_inputs.hh"
#include "param_block.hh"
#include "usb/midi_host.hh"
#include "usb/usb_connection.hh"
#include "usb/usb_midi_device.hh"
#include "util/edge_detector.hh"
#include "util/lockfree_fifo_spsc.hh"
#include <atomic>
#include <optional>
#include <span>

namespace MetaModule
{

// prox's version of MP2's PanelControls (core_m33/panel_controls.hh), which is MP1's Controls (core_m4/controls.hh):
// writes the controls into the param blocks that the A53s' audio stream reads (and passes on to the GUI).
//
// So far: USB MIDI to and from the patch (MP1's Controls::parse_midi()), the USB connection status, jack sense, and the
// panel's encoders, buttons, gate ins and headphone amp (panel_inputs.hh). TODO: DIN MIDI, as MP2's.
//
// When the A53s release a param block's semaphore (they're done with that block: the HSEM unlock interrupt), we fill
// it. MP2 fills it a frame per audio frame, from an interrupt on the SAI's frame clock, so the controls are sampled
// at the sample rate. MIDI doesn't need that, so for now we fill the whole block at once: for each frame, we send the
// patch's outgoing MIDI message that the audio stream left there, and put in one received message.
class PanelControls {
public:
	PanelControls(DoubleBufParamBlock &param_blocks);

	void start();

	// The USB connection status, for the GUI (the main loop passes it in, as on MP2)
	void set_usb_connection(UsbConnection conn) {
		usb_connection = conn;
	}

	// Routes USB MIDI between the patch and the USB MIDI host or device (whichever is connected)
	void start_midi(MidiHost &midi_host, UsbMidiDevice &midi_device);

	// Main loop
	void process();

	// Main loop: reads the jack sense expander (U1212) on I2C4, every JackSensePollMs, as MP2's. The caller holds
	// the bus (SharedI2CGuard: the A53s' codec and the FUSB302 are on it too). If the expander stops answering
	// (fail-safe), all jacks are reported as patched.
	void update_jack_sense(mdrivlib::I2CPeriph &i2c4);

private:
	template<size_t block_num>
	void fill_param_block();

	void update_metaparams(MetaParams &metaparams);
	void update_midi_connected(MetaParams &metaparams);
	void process_midi_frame(Params &params, MetaParams &metaparams);
	void route_usb_midi_rx(std::span<uint8_t> rxbuffer);

	DoubleBufParamBlock &param_blocks;
	std::atomic<UsbConnection> usb_connection = UsbConnection::None;

	PanelInputs inputs;

	MidiHost *midi_host = nullptr;
	UsbMidiDevice *midi_device = nullptr;
	// USB interrupt (device) or main loop (host: only one is connected at a time) -> fill_param_block() (HSEM
	// interrupt)
	LockFreeFifoSpsc<MidiMessage, 256> midi_usb_rx_buf;
	Midi::MessageParser midi_parser;
	EdgeStateDetector midi_usb_connected_raw;
	bool midi_usb_connected = false;

	static constexpr uint32_t JackSensePollMs = 50;
	uint32_t last_jack_sense_tm = 0;
	std::optional<uint16_t> jack_sense_reading; // bit set = pin high
	bool jack_sense_failed = false;
	// Fail-safe: this many failed reads in a row, over at least this long
	static constexpr uint32_t JackSenseFailSafeErrors = 8;
	static constexpr uint32_t JackSenseFailSafeMs = 5000;
	// And good reads in a row to leave it
	static constexpr uint32_t JackSenseRecoverReads = 2;
	uint32_t jack_sense_errors = 0;
	uint32_t jack_sense_last_ok_tm = 0;
	uint32_t jack_sense_good_reads = 0;
	bool jack_sense_failsafe = false;
	void publish_jack_sense();
	static uint16_t patched_bits(uint16_t reading);
	// Main loop -> update_metaparams(). As MetaParams::jack_senses: 1 = patched. The upper 16 bits (the audio
	// expander's) are always 1.
	std::atomic<uint32_t> jack_senses{0xFFFF'FFFF};
	std::atomic<uint8_t> jack_sense_faults{0};

	// For process(): reports the MIDI traffic on the console
	std::atomic<uint32_t> midi_rx_count{0};
	std::atomic<uint32_t> midi_tx_count{0};
	uint32_t printed_rx_count = 0;
	uint32_t printed_tx_count = 0;
	uint32_t last_print_tm = 0;
	bool printed_device_connected = false;
	bool printed_host_connected = false;
};

} // namespace MetaModule
