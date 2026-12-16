#pragma once
#include "core_m4/midi_controls.hh"
#include "panel_inputs.hh"
#include "midi/midi_message.hh"
#include "param_block.hh"
#include "usb/midi_host.hh"
#include "usb/usb_connection.hh"
#include "usb/usb_midi_device.hh"
#include "util/edge_detector.hh"
#include "util/lockfree_fifo_spsc.hh"
#include <atomic>
#include <span>

namespace MetaModule
{

// prox's version of MP2's PanelControls (core_m33/panel_controls.hh), which is MP1's Controls (core_m4/controls.hh):
// writes the controls into the param blocks that the A53s' audio stream reads (and passes on to the GUI).
//
// So far: USB MIDI to and from the patch (MP1's Controls::parse_midi()), the USB connection status, and on p1 the
// panel's encoders, buttons and gate ins (panel_inputs.hh). TODO: jack sense, the headphone amp, DIN MIDI, as MP2's.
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

private:
	template<size_t block_num>
	void fill_param_block();

	void update_metaparams(MetaParams &metaparams);
	void update_midi_connected(MetaParams &metaparams);
	void process_midi_frame(Params &params, MetaParams &metaparams);
	void route_usb_midi_rx(std::span<uint8_t> rxbuffer);

	DoubleBufParamBlock &param_blocks;
	std::atomic<UsbConnection> usb_connection = UsbConnection::None;

#ifndef PROX_EVK
	PanelInputs inputs;
#endif

	MidiHost *midi_host = nullptr;
	UsbMidiDevice *midi_device = nullptr;
	// USB interrupt (device) or main loop (host: only one is connected at a time) -> fill_param_block() (HSEM
	// interrupt)
	LockFreeFifoSpsc<MidiMessage, 256> midi_usb_rx_buf;
	Midi::MessageParser midi_parser;
	EdgeStateDetector midi_usb_connected_raw;
	bool midi_usb_connected = false;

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
