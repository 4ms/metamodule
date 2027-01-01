#include "BufferedUSART2.h"

#include "conf/wifi_uart_conf.hh"
#include "drivers/interrupt.hh"
#include "drivers/rcc.hh"
#include "drivers/uart.hh"
#include "drivers/uart_conf.hh"

#include <stm32mp1xx.h>
#include <stm32mp1xx_hal.h>
#include <stm32mp1xx_ll_usart.h>

#include <algorithm>
#include <cstdio>
#include <memory>

#include <console/pr_dbg.hh>

static mdrivlib::Uart<WifiUartConfig> commMain;
LockFreeFifoSpsc<uint8_t, 32 * 1024> BufferedUSART2::queue;
std::atomic_bool BufferedUSART2::overrunDetected;

#define USART_PERIPH UART5
#define USART_IRQ UART5_IRQn
#define USART_IRQ_PRIO 2

namespace
{

// TX goes through a ring buffer that DMA1 Stream 2 sends to the UART.
// transmit() and process_tx() both run in the M4 main loop, so no locking is needed.
// If the DMA reports a transfer error, or keeps timing out, we permanently fall
// back to feeding the UART FIFO from process_tx().
constexpr uint32_t TxBufSize = 32 * 1024;
std::unique_ptr<uint8_t[]> tx_buf; // M4 heap (DDR): there is no room in the M4's own RAM
uint32_t tx_head = 0;			   // next free byte
uint32_t tx_tail = 0;			   // first byte not sent yet
uint32_t tx_count = 0;			   // bytes queued, including the ones in the running transfer
uint32_t dma_len = 0;			   // bytes in the running transfer, 0 if none
uint32_t dma_start_tm = 0;
uint32_t dma_timeouts = 0;
bool dma_ok = true;

constexpr uint32_t MaxDmaTimeouts = 8; // consecutive, reset by any completed transfer

DMA_Stream_TypeDef *const TxStream = DMA1_Stream2;

void clear_dma_flags() {
	DMA1->LIFCR = DMA_LIFCR_CTCIF2 | DMA_LIFCR_CHTIF2 | DMA_LIFCR_CTEIF2 | DMA_LIFCR_CDMEIF2 | DMA_LIFCR_CFEIF2;
}

void stop_dma() {
	TxStream->CR &= ~DMA_SxCR_EN;
	while (TxStream->CR & DMA_SxCR_EN)
		;
	clear_dma_flags();
}

// The M4 sees its SRAM at 0x10000000, the DMA at 0x30000000. DDR is the same for both.
uint32_t dma_address(const void *p) {
	auto addr = reinterpret_cast<uint32_t>(p);
	if (addr >= 0x1000'0000 && addr < 0x1006'0000)
		return addr + 0x2000'0000;
	return addr;
}

void start_dma(uint32_t len) {
	TxStream->M0AR = dma_address(&tx_buf[tx_tail]);
	TxStream->NDTR = len;
	clear_dma_flags();
	dma_len = len;
	dma_start_tm = HAL_GetTick();
	// The ring is in DDR (normal memory): make sure the copied bytes are there before the stream reads them
	__DSB();
	TxStream->CR |= DMA_SxCR_EN;
}

// Twice the time the bytes take on the wire, plus some slack
uint32_t dma_timeout_ms(uint32_t len) {
	return len * 10 * 1000 / WifiUartConfig.baud * 2 + 50;
}

void mark_sent(uint32_t len) {
	tx_tail = (tx_tail + len) % TxBufSize;
	tx_count -= len;
}

} // namespace

void BufferedUSART2::init() {
	initPeripheral();
}

void BufferedUSART2::deinit() {
	LL_USART_DisableIT_RXFT(USART_PERIPH);
	LL_USART_DisableIT_IDLE(USART_PERIPH);
}

bool BufferedUSART2::setBaudrate(uint32_t baudRate) {
	return commMain.set_baudrate(baudRate);
}

void BufferedUSART2::initPeripheral() {
	commMain.init();
	init_tx_dma();

	// CR3.RXFTCFG can only be programmed when UE=0.
	LL_USART_Disable(USART_PERIPH);
	LL_USART_SetRXFIFOThreshold(USART_PERIPH, LL_USART_FIFOTHRESHOLD_1_2);
	LL_USART_Enable(USART_PERIPH);

	mdrivlib::Interrupt::register_and_start_isr(USART_IRQ, USART_IRQ_PRIO, 0, []() {
		// Clear ORE first in case new data comes in during the IRQ handler.
		if (LL_USART_IsActiveFlag_ORE(USART_PERIPH)) {
			LL_USART_ClearFlag_ORE(USART_PERIPH);
			overrunDetected = true;
		}
		// Not necessary to clear these, but makes debugging ISR register easier:
		LL_USART_ClearFlag_FE(USART_PERIPH);
		LL_USART_ClearFlag_NE(USART_PERIPH);
		LL_USART_ClearFlag_PE(USART_PERIPH);
		LL_USART_ClearFlag_IDLE(USART_PERIPH);

		// Drain the FIFO unconditionally
		while (LL_USART_IsActiveFlag_RXNE_RXFNE(USART_PERIPH)) {
			auto val = USART_PERIPH->RDR;
			if (!queue.put(val)) {
				queue.reset();
				overrunDetected = true;
				break;
			}
		}
	});

	// read RX from hardware to clear RXNE flag
	[[maybe_unused]] auto _ = USART_PERIPH->RDR;

	// Trigger IRQ on FIFO-threshold (1/2 = 4 bytes), plus IDLE to flush the
	// last 1-3 bytes of a burst. RXNE/RXFNE stays off so we aren't IRQ'd per byte.
	LL_USART_EnableIT_RXFT(USART_PERIPH);
	LL_USART_EnableIT_IDLE(USART_PERIPH);

	LL_USART_DisableIT_CM(USART_PERIPH);
	LL_USART_DisableIT_CTS(USART_PERIPH);
	LL_USART_DisableIT_EOB(USART_PERIPH);
	LL_USART_DisableIT_ERROR(USART_PERIPH);
	LL_USART_DisableIT_LBD(USART_PERIPH);
	LL_USART_DisableIT_PE(USART_PERIPH);
	LL_USART_DisableIT_RTO(USART_PERIPH);
	LL_USART_DisableIT_RXFF(USART_PERIPH);
	LL_USART_DisableIT_RXNE_RXFNE(USART_PERIPH);
	LL_USART_DisableIT_TC(USART_PERIPH);
	LL_USART_DisableIT_TCBGT(USART_PERIPH);
	LL_USART_DisableIT_TXE_TXFNF(USART_PERIPH);
	LL_USART_DisableIT_TXFE(USART_PERIPH);
	LL_USART_DisableIT_TXFT(USART_PERIPH);
	LL_USART_DisableIT_WKUP(USART_PERIPH);
}

void BufferedUSART2::init_tx_dma() {
	if (!tx_buf)
		tx_buf = std::make_unique<uint8_t[]>(TxBufSize);

	mdrivlib::core_m4::RCC_Enable::DMA1_::set();
	mdrivlib::core_m4::RCC_Enable::DMAMUX_::set();

	// DMAMUX1 channels 0..7 feed DMA1 streams 0..7
	DMAMUX1_Channel2->CCR = DMA_REQUEST_UART5_TX;

	TxStream->CR = 0;
	while (TxStream->CR & DMA_SxCR_EN)
		;
	clear_dma_flags();

	TxStream->PAR = reinterpret_cast<uint32_t>(&USART_PERIPH->TDR);
	// Byte-wise, memory-increment, memory-to-peripheral, direct mode.
	// Bit 20 (TRBUFF, reserved in RM0436 but implemented): required on UART
	// streams, see uart_console_drain.hh (MP15 errata ES0438 2.6.1)
	constexpr uint32_t DMA_SxCR_TRBUFF = 1u << 20;
	TxStream->CR = DMA_SxCR_MINC | DMA_SxCR_DIR_0 | DMA_SxCR_TRBUFF;
	TxStream->FCR = 0;

	// UART5 requests DMA whenever its TX FIFO has room
	USART_PERIPH->CR3 |= USART_CR3_DMAT;
}

void BufferedUSART2::transmit(std::span<const uint8_t> data) {
	if (!tx_buf) {
		for (auto b : data)
			commMain.transmit(b);
		return;
	}

	while (data.size()) {
		while (tx_count == TxBufSize)
			process_tx();

		// Copy as much as fits before the end of the ring
		auto len = std::min<uint32_t>({data.size(), TxBufSize - tx_count, TxBufSize - tx_head});
		std::copy_n(data.data(), len, &tx_buf[tx_head]);
		tx_head = (tx_head + len) % TxBufSize;
		tx_count += len;
		data = data.subspan(len);
	}
}

void BufferedUSART2::process_tx() {
	if (!tx_buf)
		return;

	if (dma_len) {
		auto flags = DMA1->LISR;

		if (flags & DMA_LISR_TEIF2) {
			// Bus error: give up DMA for good, resend from where it stopped
			auto sent = dma_len - TxStream->NDTR;
			stop_dma();
			mark_sent(sent);
			dma_len = 0;
			dma_ok = false;
			printf("Wifi: UART TX DMA error (LISR=0x%08lx), using FIFO\n", flags);

		} else if (flags & DMA_LISR_TCIF2) {
			stop_dma();
			mark_sent(dma_len);
			dma_len = 0;
			dma_timeouts = 0;

		} else if (HAL_GetTick() - dma_start_tm > dma_timeout_ms(dma_len)) {
			// The stream stopped making progress: pick up from wherever it got to.
			// The byte the stream has read but not written yet may be lost.
			stop_dma();
			mark_sent(dma_len - TxStream->NDTR);
			dma_len = 0;
			if (++dma_timeouts >= MaxDmaTimeouts) {
				dma_ok = false;
				printf("Wifi: UART TX DMA timed out %lu times, using FIFO\n", dma_timeouts);
			}

		} else {
			return; // still sending
		}
	}

	if (tx_count == 0)
		return;

	if (dma_ok) {
		// One contiguous part of the ring per transfer
		start_dma(std::min(tx_count, TxBufSize - tx_tail));
	} else {
		while (tx_count && (USART_PERIPH->ISR & USART_ISR_TXE_TXFNF)) {
			USART_PERIPH->TDR = tx_buf[tx_tail];
			mark_sent(1);
		}
	}
}

std::optional<uint8_t> BufferedUSART2::receive() {
	return queue.get();
}
