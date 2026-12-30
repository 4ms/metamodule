#pragma once
#include "conf/hsem_conf.hh"
#include "console/console_buffer_reader.hh"
#include "console/console_routing.hh"
#include "core_a7/mp1_uart_log.hh"
#include "drivers/hsem.hh"
#include "drivers/interrupt.hh"
#include "drivers/rcc.hh"
#include "usb/device_cdc/console_commands.hh"
#include "util/lockfree_fifo_spsc.hh"
#include <cstdio>

namespace MetaModule
{

// Write the console buffers to the UART, as needed. Runs on the M4 in the main
// context.
//
// TX uses DMA: process() assembles a chunk into the bounce buffer and starts a
// DMA transfer.
// If the DMA reports a transfer error, or keeps stalling, we permanently fall
// back to feeding UART->TDR fifo directly.
//
// RX is received in the UART interrupt into rx_fifo, so commands typed while
// the main loop is held up (e.g. by a USB drive write) don't overflow the
// UART's own FIFO.
class UartConsoleDrain {
public:
	UartConsoleDrain(std::array<ConcurrentBuffer *, ConsoleBufferReader::NumBuffers> buffers,
					 DevDriveBlock &dev_drive_msgs)
		: reader{buffers}
		, commands{reader, dev_drive_msgs, ConsoleCommands::Console::Uart} {
		Mp1UartLog::init();
		init_dma();
		init_rx();
	}

	void set_color(bool enabled) {
		reader.set_color(enabled);
	}

	void process() {
		if (ConsoleRouting::usb_console_active) {
			usb_was_active = true;
			// Not meant for the USB console: drop it
			while (rx_fifo.get())
				;
			return;
		}
		if (usb_was_active) {
			usb_was_active = false;
			// The USB console already displayed everything up to this point
			reader.resync();
		}

		auto uart = Mp1UartLog::uart_regs();

		poll_rx(uart);
		commands.process(HAL_GetTick());

		if (dma_running) {
			const auto flags = DMA1->LISR;

			if (flags & DMA_LISR_TEIF1) {
				// Bus error reading the bounce buffer or writing TDR: give up dma for good
				stop_dma();
				dma_ok = false;
				unlock();
				// Deliberately not pr_err(): must be visible at any log level
				printf("<console: UART TX DMA error (LISR=0x%08x), using FIFO fallback>\n", (unsigned)flags);

			} else if (flags & DMA_LISR_TCIF1) {
				stop_dma();
				tx_pos = tx_len = 0;
				dma_stalls = 0;
				unlock();

			} else if (dma_stalled(flags) || dma_timed_out()) {
				// The stream stopped making progress: pick up from wherever it
				// got to, and give up on DMA if it keeps happening
				abort_dma();
				unlock();
				if (++dma_stalls >= MaxDmaStalls) {
					dma_ok = false;
					printf("<console: UART TX DMA stalled %u times (LISR=0x%08x), using FIFO fallback>\n",
						   (unsigned)dma_stalls,
						   (unsigned)flags);
				}

			} else {
				return; // still transferring
			}
		}

		// Fetch the next chunk if none is pending
		if (tx_pos >= tx_len) {
			tx_pos = 0;
			tx_len = reader.next_chunk(bounce);
			if (tx_len == 0)
				return;
		}

		// Exclude cores doing direct UART writes while we transmit.
		// Those only happen during early boot. Held until the xfer completes
		if (mdrivlib::HWSemaphore<UartLock>::lock(M4LockId) != mdrivlib::HWSemaphoreFlag::LockedOk)
			return;

		if (dma_ok) {
			start_dma(&bounce[tx_pos], tx_len - tx_pos);
		} else {
			while (tx_pos < tx_len && (uart->ISR & USART_ISR_TXE_TXFNF))
				uart->TDR = bounce[tx_pos++];
			unlock();
		}
	}

private:
	void poll_rx(USART_TypeDef *uart) {
		// The A7 sets up the UART, and may do it again after init_rx()
		if (!(uart->CR1 & USART_CR1_RXNEIE_RXFNEIE))
			uart->CR1 |= USART_CR1_RXNEIE_RXFNEIE;

		// Same commands as the USB console
		while (auto c = rx_fifo.get())
			commands.put(*c);
	}

	void init_rx() {
		mdrivlib::Interrupt::register_and_start_isr(UART7_IRQn, RxIrqPriority, 0, [this] {
			auto uart = Mp1UartLog::uart_regs();
			if (uart->ISR & USART_ISR_ORE)
				uart->ICR = USART_ICR_ORECF;
			while (uart->ISR & USART_ISR_RXNE_RXFNE) {
				const auto c = static_cast<uint8_t>(uart->RDR);
				rx_fifo.put(c); // dropped if full
			}
		});
		Mp1UartLog::uart_regs()->CR1 |= USART_CR1_RXNEIE_RXFNEIE;
	}

	void init_dma() {
		mdrivlib::core_m4::RCC_Enable::DMA1_::set();
		mdrivlib::core_m4::RCC_Enable::DMAMUX_::set();

		// DMAMUX1 channels 0..7 feed DMA1 streams 0..7
		DMAMUX1_Channel1->CCR = DMA_REQUEST_UART7_TX;

		DMA1_Stream1->CR = 0;
		while (DMA1_Stream1->CR & DMA_SxCR_EN)
			;
		clear_dma_flags();

		DMA1_Stream1->PAR = reinterpret_cast<uint32_t>(&Mp1UartLog::uart_regs()->TDR);
		// Byte-wise, memory-increment, memory-to-peripheral, direct mode.
		// Bit 20 (TRBUFF, reserved in RM0436 but implemented): alternate
		// REQ/ACK protocol, required on UART streams or else the stream can
		// lock up when another stream transfers concurrently (MP15 errata
		// ES0438 2.6.1 "USART/UART/LPUART DMA transfer abort")
		constexpr uint32_t DMA_SxCR_TRBUFF = 1u << 20;
		DMA1_Stream1->CR = DMA_SxCR_MINC | DMA_SxCR_DIR_0 | DMA_SxCR_TRBUFF;

		// Direct mode: at 115200 baud there's no bus latency for a FIFO to
		// smooth out, and aborting a transfer would silently drop whatever
		// bytes the FIFO still held (NDTR counts them as sent)
		DMA1_Stream1->FCR = 0;

		// UART7 raises a DMA request whenever its TX FIFO has room. Harmless
		// for direct (CPU putchar) writes while the stream is disabled.
		Mp1UartLog::uart_regs()->CR3 |= USART_CR3_DMAT;
	}

	void start_dma(const uint8_t *ptr, size_t len) {
		DMA1_Stream1->M0AR = dma_address(ptr);
		DMA1_Stream1->NDTR = len;
		clear_dma_flags();
		last_ndtr = len;
		last_progress_tm = HAL_GetTick();
		DMA1_Stream1->CR |= DMA_SxCR_EN;
		dma_running = true;
		dma_start_tm = HAL_GetTick();
	}

	void stop_dma() {
		DMA1_Stream1->CR &= ~DMA_SxCR_EN;
		while (DMA1_Stream1->CR & DMA_SxCR_EN)
			;
		clear_dma_flags();
		dma_running = false;
	}

	// FIFO/direct-mode error with NDTR not advancing: the stream is wedged
	bool dma_stalled(uint32_t flags) {
		if (!(flags & (DMA_LISR_FEIF1 | DMA_LISR_DMEIF1)))
			return false;
		auto ndtr = DMA1_Stream1->NDTR;
		auto now = HAL_GetTick();
		if (ndtr != last_ndtr) {
			last_ndtr = ndtr;
			last_progress_tm = now;
			return false;
		}
		return (now - last_progress_tm) > StallTimeoutMs;
	}

	// Backstop for a stream that stops without raising any flag at all:
	// without this, dma_running would never clear and the console would wedge
	bool dma_timed_out() const {
		return (HAL_GetTick() - dma_start_tm) >= DmaTimeoutMs;
	}

	// Stop the stream and adjust tx_pos so the next transfer resumes where
	// this one stopped. The byte preloaded into the DMA FIFO (direct mode) is
	// counted by NDTR as sent but may be discarded, so up to one character of
	// output can be lost
	void abort_dma() {
		DMA1_Stream1->CR &= ~DMA_SxCR_EN;
		while (DMA1_Stream1->CR & DMA_SxCR_EN)
			;
		tx_pos = tx_len - DMA1_Stream1->NDTR;
		clear_dma_flags();
		dma_running = false;
	}

	static void clear_dma_flags() {
		DMA1->LIFCR = DMA_LIFCR_CTCIF1 | DMA_LIFCR_CHTIF1 | DMA_LIFCR_CTEIF1 | DMA_LIFCR_CDMEIF1 | DMA_LIFCR_CFEIF1;
	}

	// The M4 sees 0x10000000, but DMA sees 0x30000000 (maybe? TODO: this works but is it right?)
	static uint32_t dma_address(const void *p) {
		auto addr = reinterpret_cast<uint32_t>(p);
		if (addr >= 0x1000'0000 && addr < 0x1006'0000)
			return addr + 0x2000'0000;
		return addr;
	}

	static void unlock() {
		mdrivlib::HWSemaphore<UartLock>::unlock(M4LockId);
	}

	static constexpr uint32_t M4LockId = UartLockM4Drain;

	// A full bounce buffer is ~23ms at 115200 baud
	static constexpr uint32_t DmaTimeoutMs = 250;

	// A 256-byte chunk takes ~22ms at 115200 baud, set the stall timeout to ~4x that
	static constexpr uint32_t StallTimeoutMs = 100;
	static constexpr uint32_t MaxDmaStalls = 8; // consecutive, reset by any completed transfer

	ConsoleBufferReader reader;
	ConsoleCommands commands;
	LockFreeFifoSpsc<uint8_t, 256> rx_fifo;
	// Above the USB OTG interrupt (3), so a long USB handler can't overflow the UART FIFO
	static constexpr unsigned RxIrqPriority = 2;
	std::array<uint8_t, 256> bounce;
	size_t tx_pos = 0;
	size_t tx_len = 0;
	uint32_t last_ndtr = 0;
	uint32_t last_progress_tm = 0;
	uint32_t dma_start_tm = 0;
	uint32_t dma_stalls = 0;
	bool usb_was_active = false;
	bool dma_running = false;
	bool dma_ok = true;
};

} // namespace MetaModule
