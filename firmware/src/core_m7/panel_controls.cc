#include "panel_controls.hh"
#include "conf/hsem_conf.hh"
#include "conf/jack_sense_conf.hh"
#include "conf/jack_sense_expander_conf.hh"
#include "drivers/hsem.hh"
#include <cstdio>

namespace MetaModule
{

using namespace mdrivlib;

namespace
{
// Same as MP1's Controls::clear_rx_message()
void clear_rx_message(Params &params) {
	params.raw_msg = MidiMessage{};
	params.midi_port = 0;
	params.midi_event.type = Midi::Event::Type::None;
	params.midi_event.port = 0;
}

constexpr uint8_t TCA9555_InputPort0 = 0x00;
} // namespace

PanelControls::PanelControls(DoubleBufParamBlock &param_blocks)
	: param_blocks{param_blocks} {
}

void PanelControls::start() {
	// Same as MP1's Controls::start(). The MU interrupt (the HSEM unlock events) is above the USB's, which feeds
	// midi_usb_rx_buf.
	HWSemaphore<ParamsBuf1Lock>::clear_ISR();
	HWSemaphore<ParamsBuf1Lock>::disable_channel_ISR();
	HWSemaphoreGlobalBase::register_channel_ISR<ParamsBuf1Lock>([this] { fill_param_block<0>(); });

	HWSemaphore<ParamsBuf2Lock>::clear_ISR();
	HWSemaphore<ParamsBuf2Lock>::disable_channel_ISR();
	HWSemaphoreGlobalBase::register_channel_ISR<ParamsBuf2Lock>([this] { fill_param_block<1>(); });

	HWSemaphore<ParamsBuf1Lock>::enable_channel_ISR();
	HWSemaphore<ParamsBuf2Lock>::enable_channel_ISR();
	HWSemaphoreGlobalBase::enable_all_handlers(1, 0);

	// (At the HSEM interrupt's priority: its fill_param_block() reads the controls)
	inputs.start(1, 0);
}

void PanelControls::start_midi(MidiHost &midi_host, UsbMidiDevice &midi_device) {
	this->midi_host = &midi_host;

	// Same as MP1's Controls::start()
	midi_host.set_rx_callback([this, &midi_host](std::span<uint8_t> rxbuffer) {
		route_usb_midi_rx(rxbuffer);
		midi_host.receive();
	});
	midi_device.set_rx_callback([this](std::span<uint8_t> rxbuffer) { route_usb_midi_rx(rxbuffer); });

	// Last: fill_param_block() checks this
	this->midi_device = &midi_device;
}

// The A53s just released this block's semaphore: they're done with it (the audio stream reads the other block now,
// and this one next)
template<size_t block_num>
void PanelControls::fill_param_block() {
	auto &block = param_blocks[block_num];

	update_metaparams(block.metaparams);
	inputs.update_metaparams(block.metaparams);
	auto gate_ins = inputs.gate_ins();

	for (auto &params : block.params) {
		params.gate_ins = gate_ins;
		process_midi_frame(params, block.metaparams);
	}
}

void PanelControls::update_metaparams(MetaParams &metaparams) {
	metaparams.usb_connection = usb_connection;

	metaparams.jack_senses = jack_senses.load(std::memory_order_relaxed);
	metaparams.jack_sense_faults = jack_sense_faults.load(std::memory_order_relaxed);

	update_midi_connected(metaparams);
	// TODO(p1): the DIN5 jacks (MP2: 1 << Midi::Event::DIN5)
	metaparams.midi_ports_connected = midi_usb_connected ? (1 << Midi::Event::USB) : 0;
}

// Same as MP1's Controls::update_midi_connected()
void PanelControls::update_midi_connected(MetaParams &metaparams) {
	if (midi_device) {
		midi_usb_connected_raw.update(midi_host->is_connected() || midi_device->is_connected());

		if (midi_usb_connected_raw.went_low())
			midi_parser.start_all_notes_off_sequence();

		if (midi_usb_connected_raw.went_high())
			midi_usb_connected = true;
	}

	if (metaparams.midi_poly_chans > 0)
		midi_parser.set_poly_num(metaparams.midi_poly_chans);

	midi_parser.set_14bit_mode(metaparams.midi_14bit_mode);
}

// MP1's Controls::parse_midi(), for one frame (MP2's PanelControls::process_midi_frame(), without DIN5)
void PanelControls::process_midi_frame(Params &params, MetaParams &metaparams) {
	// The audio stream left this frame's outgoing message here, for the one port the module chose
	if (MidiMessage out_msg = params.raw_msg; out_msg.raw() != MidiMessage{}.raw()) {
		if (params.midi_port == Midi::Event::Port::USB && midi_usb_connected_raw.is_high()) {
			std::array<uint8_t, 4> bytes;
			out_msg.make_usb_msg(bytes);
			bool sent = midi_host->is_connected() ? midi_host->transmit(bytes) : midi_device->transmit(bytes);
			if (sent)
				midi_tx_count.fetch_add(1, std::memory_order_relaxed);
		}
	}

	if (auto msg = midi_usb_rx_buf.get(); msg.has_value()) {
		params.raw_msg = msg.value();
		params.midi_port = Midi::Event::Port::USB;
		params.midi_event = midi_parser.parse(msg.value());
		params.midi_event.port = Midi::Event::Port::USB;

	} else if (auto noteoff = midi_parser.step_all_notes_off_sequence()) {
		if (noteoff->type == Midi::Event::Type::None) {
			midi_usb_connected = false;
			metaparams.midi_ports_connected &= ~(1 << Midi::Event::USB);
			clear_rx_message(params);
		} else {
			// The panic sequence is a USB-disconnect artifact, not something a jack sent
			params.midi_event = *noteoff;
			params.midi_event.port = Midi::Event::Port::USB;
			params.raw_msg = {0x80, noteoff->note, 0};
			params.midi_port = Midi::Event::Port::USB;
		}

	} else {
		clear_rx_message(params);
	}
}

// USB interrupt (device) or main loop (host)
void PanelControls::route_usb_midi_rx(std::span<uint8_t> rxbuffer) {
	while (rxbuffer.size() >= 4) {
		// (USB-MIDI packets with code index 0 are padding)
		if ((rxbuffer[0] & 0x0F) != 0) {
			midi_usb_rx_buf.put(MidiMessage{rxbuffer[0], rxbuffer[1], rxbuffer[2], rxbuffer[3]});
			midi_rx_count.fetch_add(1, std::memory_order_relaxed);
		}
		rxbuffer = rxbuffer.subspan(4);
	}
}

// As MP2's PanelControls::update_jack_sense()
void PanelControls::update_jack_sense(mdrivlib::I2CPeriph &i2c4) {
	auto now = HAL_GetTick();
	if (now - last_jack_sense_tm < JackSensePollMs)
		return;
	last_jack_sense_tm = now;

	std::array<uint8_t, 2> rx{};
	if (i2c4.mem_read(JackSense::gpio_expander_conf.addr << 1, TCA9555_InputPort0, 1, rx.data(), rx.size()) !=
		mdrivlib::I2CPeriph::I2C_NO_ERR)
	{
		if (!jack_sense_failed)
			printf("M7: jack sense expander U1212: read FAILED\n");
		jack_sense_failed = true;

		jack_sense_errors++;
		jack_sense_good_reads = 0;
		if (!jack_sense_failsafe && jack_sense_errors >= JackSenseFailSafeErrors &&
			now - jack_sense_last_ok_tm >= JackSenseFailSafeMs)
		{
			jack_sense_failsafe = true;
			printf("M7: jack sense expander not responding: reporting all jacks as patched\n");
		}
		publish_jack_sense();
		return;
	}
	jack_sense_failed = false;

	uint16_t reading = (rx[1] << 8) | rx[0];
	auto prev = jack_sense_reading;
	jack_sense_reading = reading;

	jack_sense_errors = 0;
	jack_sense_last_ok_tm = now;
	if (jack_sense_failsafe && ++jack_sense_good_reads >= JackSenseRecoverReads) {
		jack_sense_failsafe = false;
		printf("M7: jack sense expander responding again\n");
	}
	publish_jack_sense();

	// jacksense_pin_order: panel jacks (ins, then outs) -> bits
	auto patched = patched_bits(reading);
	for (unsigned jack = 0; jack < std::size(jacksense_pin_order); jack++) {
		auto bit = jacksense_pin_order[jack];
		if (!prev || (((reading ^ *prev) >> bit) & 1)) {
			auto name = jack < PanelDef::NumUserFacingInJacks ?
							PanelDef::InJackNames[jack] :
							PanelDef::OutJackNames[jack - PanelDef::NumUserFacingInJacks];
			bool is_patched = (patched >> bit) & 1;
			// (At startup, only the patched ones)
			if (prev || is_patched)
				printf("Jack sense: %.*s %s\n", int(name.size()), name.data(), is_patched ? "patched" : "unpatched");
		}
	}
}

// The expander's reading -> 1 = patched (jack_sense_conf.hh)
uint16_t PanelControls::patched_bits(uint16_t reading) {
	return jack_sense_pin_high_when_patched ? reading : uint16_t(~reading);
}

// As MP1's SensePinReader::publish()
void PanelControls::publish_jack_sense() {
	uint16_t main_jacksense = (jack_sense_failsafe || !jack_sense_reading) ? 0xFFFF : patched_bits(*jack_sense_reading);
	uint16_t ext_jacksense = 0xFFFF;
	jack_senses.store(main_jacksense | (uint32_t(ext_jacksense) << 16), std::memory_order_relaxed);
	jack_sense_faults.store(jack_sense_failsafe ? JackSenseFault::MainFailed : 0, std::memory_order_relaxed);
}

// Bring-up: reports the panel's controls, and the USB MIDI connection and traffic, on the console
void PanelControls::process() {
	inputs.process();

	if (midi_device && midi_device->is_connected() != printed_device_connected) {
		printed_device_connected = midi_device->is_connected();
		printf("M7: USB MIDI (as a device) %s\n", printed_device_connected ? "connected" : "disconnected");
	}
	if (midi_host && midi_host->is_connected() != printed_host_connected) {
		printed_host_connected = midi_host->is_connected();
		printf("M7: USB MIDI (as a host) %s\n", printed_host_connected ? "connected" : "disconnected");
	}

	auto now = HAL_GetTick();
	if (now - last_print_tm < 1000)
		return;
	last_print_tm = now;

	auto rx = midi_rx_count.load(std::memory_order_relaxed);
	auto tx = midi_tx_count.load(std::memory_order_relaxed);
	if (rx != printed_rx_count || tx != printed_tx_count) {
		printf("M7: USB MIDI: %lu messages in, %lu out\n",
			   (unsigned long)(rx - printed_rx_count),
			   (unsigned long)(tx - printed_tx_count));
		printed_rx_count = rx;
		printed_tx_count = tx;
	}
}

} // namespace MetaModule
