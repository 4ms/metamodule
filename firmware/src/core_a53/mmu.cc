// The A53s' MMU (prox): identity map of the memory map in system/linker/memory_prox.ld.
// From mdrivlib's target/imx8mn_ca53/templates/mmu_ca53.cc (as imx8mn-bringup/mmu.cc), with the regions shared with
// the M7 and the DMA buffers non-cacheable.
//
// 32-bit VA = PA. TTBR0 points to a level-1 table of 1GB entries; the first three GB are split into 2MB blocks.

#include "boot/page_table.hh"
#include "drivers/system_reg.hh"
#include "ld.h"
#include <stddef.h>
#include <stdint.h>

using namespace mdrivlib;

#define TCR_T0SZ_32BIT (32ULL << 0)
#define TCR_IPS_32BIT (0ULL << 32)
#define TCR_TG0_4K (0ULL << 14)
#define TCR_SH0_INNER (3ULL << 12)
#define TCR_ORGN0_WBWA (1ULL << 10)
#define TCR_IRGN0_WBWA (1ULL << 8)
#define TCR_EPD1_DISABLE (1ULL << 23)

alignas(4096) MMU::PageTable<1024 * 1024 * 1024, 0x00000000> L1;
alignas(4096) MMU::PageTable<2 * 1024 * 1024, 0x00000000> L2_low;
alignas(4096) MMU::PageTable<2 * 1024 * 1024, 0x40000000> L2_ddr0;
alignas(4096) MMU::PageTable<2 * 1024 * 1024, 0x80000000> L2_ddr1;

// The linker script's .noncachable section: 2MB-aligned, or empty
extern char _noncachable_start[];
extern char _noncachable_end[];

static bool is_init = false;

static void populate_tables() {
	if (get_core_id() != 0)
		return;
	if (is_init)
		return;

	L1.clear();
	L2_low.clear();
	L2_ddr0.clear();
	L2_ddr1.clear();

	L1.table_entry(0x00000000, L2_low);
	L1.table_entry(0x40000000, L2_ddr0);
	L1.table_entry(0x80000000, L2_ddr1);

	// 0x00000000-0x00BFFFFF: boot ROM, OCRAM_S, the M7's TCMs (0x007E0000-0x0081FFFF), OCRAM (BL31 is at 0x00960000):
	// Device memory, which is never read speculatively
	L2_low.fill_block_entries(0x00000000, 0x00C00000, MMU::MemType::Device, MMU::AccessRW | MMU::PrivExecuteNever);
	// FlexSPI memory-mapped reads
	L2_low.fill_block_entries(0x08000000, 0x10000000, MMU::MemType::Device, MMU::AccessRW | MMU::PrivExecuteNever);
	// Peripherals (AIPS1-5, GIC, DDR controller, ...)
	L2_low.fill_block_entries(0x30000000, 0x40000000, MMU::MemType::Device, MMU::AccessRW | MMU::PrivExecuteNever);

	// DDR 0x40000000-0x7FFFFFFF: the image and the heap. 0x56000000-0x57FFFFFF is left unmapped: OP-TEE, if the boot
	// image has it, is there, and TZASC blocks non-secure accesses (even speculative ones, which would be an SError).
	L2_ddr0.fill_block_entries(0x40000000, 0x56000000, MMU::MemType::Normal, MMU::AccessRW);
	L2_ddr0.fill_block_entries(0x58000000, 0x80000000, MMU::MemType::Normal, MMU::AccessRW);
	L2_ddr0.fill_block_entries(reinterpret_cast<uintptr_t>(_noncachable_start),
							   reinterpret_cast<uintptr_t>(_noncachable_end),
							   MMU::MemType::Noncache,
							   MMU::AccessRW);

	// DDR 0x82000000-0xBFFFFFFF: the memory shared with the M7 and the DMA buffers (non-cacheable), the framebuffers,
	// the M7's region (cacheable: we load its image, then clean it), and the rest. 0x80000000-0x81FFFFFF is left
	// unmapped (_RESERVED_DDR in memory_prox.ld: the boot firmware restricts it).
	L2_ddr1.fill_block_entries(0x82000000, 0xC0000000, MMU::MemType::Normal, MMU::AccessRW);
	// (The linker symbols, not ld.h's constants: this runs before the C++ static constructors)
	auto addr = [](char *sym) { return reinterpret_cast<uintptr_t>(sym); };
	L2_ddr1.fill_block_entries(addr(_SHAREDMEM), addr(_SHAREDMEM_END), MMU::MemType::Noncache, MMU::AccessRW);
	L2_ddr1.fill_block_entries(addr(_DMABUF), addr(_DMABUF) + addr(_DMABUF_SZ), MMU::MemType::Noncache, MMU::AccessRW);

	is_init = true;
	dsb_sy();
}

extern "C" void mmu_enable() {
	// Core 0 cleans+invalidates the whole data cache before turning it on. Cores 1-3 must not: PSCI starts them with
	// clean caches, and a set/way flush of the shared L2 while core 0 is running isn't safe.
	if (get_core_id() == 0)
		dcache_civac_all();
	ic_iallu();
	dsb_sy();
	isb();

	populate_tables();

	write_ttbr0_el1(L1.base());
	write_mair_el1(MMU::MAIR);

	constexpr uint64_t tcr_el1 = TCR_T0SZ_32BIT | TCR_TG0_4K | TCR_SH0_INNER | TCR_ORGN0_WBWA | TCR_IRGN0_WBWA |
								 TCR_EPD1_DISABLE | TCR_IPS_32BIT;
	write_tcr_el1(tcr_el1);

	dsb_sy();
	isb();
	tlbi_vmalle1is();
	dsb_sy();
	isb();

	uint64_t sctlr = read_sctlr_el1();
	sctlr |= (SCTLR_M | SCTLR_C | SCTLR_I);
	write_sctlr_el1(sctlr);
	isb();

	// .noncachable is NOLOAD, like .bss, but startup doesn't clear it: zero it here, before the C++ static
	// constructors run
	if (get_core_id() == 0) {
		for (auto p = reinterpret_cast<volatile uint64_t *>(_noncachable_start);
			 p < reinterpret_cast<volatile uint64_t *>(_noncachable_end);
			 p++)
			*p = 0;
	}
}
