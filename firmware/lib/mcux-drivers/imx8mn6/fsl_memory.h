/*
 * MetaModule: the i.MX8MN Cortex-M7's memory address conversion, as NXP's MCUX fsl_memory.h for the i.MX8M
 * (written from the reference manual, not copied: NXP's isn't in the files vendored here).
 *
 * DMA masters (e.g. the uSDHC's ADMA) see the M7's TCMs at different addresses than the M7 does:
 *   ITCM: M7 0x00000000-0x0001FFFF = system 0x007E0000-0x007FFFFF
 *   DTCM: M7 0x20000000-0x2001FFFF = system 0x00800000-0x0081FFFF
 * Everything else (OCRAM, DDR, peripherals) is at the same address.
 */
#ifndef FSL_MEMORY_H_
#define FSL_MEMORY_H_

#include "fsl_common.h"

typedef enum _mem_direction {
	kMEMORY_Local2DMA = 0,
	kMEMORY_DMA2Local,
} mem_direction_t;

#define FSL_MEM_M7_ITCM_BEGIN 0x00000000U
#define FSL_MEM_M7_ITCM_END 0x0001FFFFU
#define FSL_MEM_M7_DTCM_BEGIN 0x20000000U
#define FSL_MEM_M7_DTCM_END 0x2001FFFFU
#define FSL_MEM_SYS_ITCM_BEGIN 0x007E0000U
#define FSL_MEM_SYS_ITCM_END 0x007FFFFFU
#define FSL_MEM_SYS_DTCM_BEGIN 0x00800000U
#define FSL_MEM_SYS_DTCM_END 0x0081FFFFU

static inline uint32_t MEMORY_ConvertMemoryMapAddress(uint32_t addr, mem_direction_t direction) {
	if (direction == kMEMORY_Local2DMA) {
		if (addr <= FSL_MEM_M7_ITCM_END)
			return addr - FSL_MEM_M7_ITCM_BEGIN + FSL_MEM_SYS_ITCM_BEGIN;
		if (addr >= FSL_MEM_M7_DTCM_BEGIN && addr <= FSL_MEM_M7_DTCM_END)
			return addr - FSL_MEM_M7_DTCM_BEGIN + FSL_MEM_SYS_DTCM_BEGIN;
	} else {
		if (addr >= FSL_MEM_SYS_ITCM_BEGIN && addr <= FSL_MEM_SYS_ITCM_END)
			return addr - FSL_MEM_SYS_ITCM_BEGIN + FSL_MEM_M7_ITCM_BEGIN;
		if (addr >= FSL_MEM_SYS_DTCM_BEGIN && addr <= FSL_MEM_SYS_DTCM_END)
			return addr - FSL_MEM_SYS_DTCM_BEGIN + FSL_MEM_M7_DTCM_BEGIN;
	}
	return addr;
}

#endif /* FSL_MEMORY_H_ */
