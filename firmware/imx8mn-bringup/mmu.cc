// MMU setup template for the i.MX8MN Cortex-A53 at EL1.
// Copy this file into your project and edit populate_tables() to match your memory map.
//
// 32-bit VA = PA (identity map). TTBR0 points to a level-1 table of 1GB entries; the first two GB
// are split into 2MB blocks.

#include "boot/page_table.hh"
#include "drivers/system_reg.hh"
#include <stddef.h>
#include <stdint.h>

using namespace mdrivlib;

// TCR_EL1 bits
#define TCR_T0SZ_32BIT (32ULL << 0)		  // 32-bit VA: translation starts at level 1
#define TCR_IPS_32BIT (0ULL << 32)		  // 32-bit PA
#define TCR_TG0_4K (0ULL << 14)			  // 4kB granule
#define TCR_SH0_INNER (3ULL << 12)		  // table walks: inner shareable
#define TCR_ORGN0_WBWA (1ULL << 10)		  // table walks: outer WB/WA
#define TCR_IRGN0_WBWA (1ULL << 8)		  // table walks: inner WB/WA
#define TCR_EPD1_DISABLE (1ULL << 23)	  // no TTBR1 walks

// Level 1: 4 x 1GB. Level 2: 2MB blocks for 0x00000000-0x3FFFFFFF and 0x40000000-0x7FFFFFFF.
alignas(4096) MMU::PageTable<1024 * 1024 * 1024, 0x00000000> L1;
alignas(4096) MMU::PageTable<2 * 1024 * 1024, 0x00000000> L2_low;
alignas(4096) MMU::PageTable<2 * 1024 * 1024, 0x40000000> L2_ddr;

// The linker script's .noncachable section: 2MB-aligned (one level-2 block or more), or empty.
// For memory that a DMA master reads or writes while the CPU does, e.g. DMA descriptor tables.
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
	L2_ddr.clear();

	L1.table_entry(0x00000000, L2_low);
	L1.table_entry(0x40000000, L2_ddr);

	// 0x00000000-0x00BFFFFF: boot ROM, OCRAM_S (0x00180000), M7 TCM (0x007E0000-0x0081FFFF),
	// OCRAM (0x00900000-0x0097FFFF). BL31 is in OCRAM at 0x00960000, so this is Device memory, which
	// is never read speculatively. (Map smaller pages as Normal memory if you need to run from OCRAM.)
	L2_low.fill_block_entries(0x00000000, 0x00C00000, MMU::MemType::Device, MMU::AccessRW | MMU::PrivExecuteNever);

	// 0x08000000-0x0FFFFFFF: FlexSPI (QSPI NOR) memory-mapped reads
	L2_low.fill_block_entries(0x08000000, 0x10000000, MMU::MemType::Device, MMU::AccessRW | MMU::PrivExecuteNever);

	// 0x30000000-0x3FFFFFFF: peripherals (AIPS1-5, GIC at 0x38800000, DDR controller, ...)
	L2_low.fill_block_entries(0x30000000, 0x40000000, MMU::MemType::Device, MMU::AccessRW | MMU::PrivExecuteNever);

	// DDR: 0x40000000-0xBFFFFFFF on the 8MNANOLPD4-EVK (2GB).
	// Leave 0x56000000-0x57FFFFFF unmapped: OP-TEE, if the boot image has it, is there, and TZASC
	// blocks non-secure accesses (even speculative ones, which would give an SError).
	L2_ddr.fill_block_entries(0x40000000, 0x56000000, MMU::MemType::Normal, MMU::AccessRW);
	L2_ddr.fill_block_entries(0x58000000, 0x80000000, MMU::MemType::Normal, MMU::AccessRW);
	L2_ddr.fill_block_entries(reinterpret_cast<uintptr_t>(_noncachable_start),
							  reinterpret_cast<uintptr_t>(_noncachable_end),
							  MMU::MemType::Noncache,
							  MMU::AccessRW);
	for (uint64_t a = 0x80000000; a < 0xC0000000; a += 1024 * 1024 * 1024)
		L1.block_entry(a, MMU::MemType::Normal, MMU::AccessRW);

	is_init = true;
	dsb_sy();
}

extern "C" void mmu_enable() {
	// Core 0 cleans+invalidates the whole data cache (L1 and the shared L2) before turning it on.
	// Cores 1-3 must not: PSCI starts them with clean caches, and a set/way flush of the shared L2
	// while core 0 is running isn't safe.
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
