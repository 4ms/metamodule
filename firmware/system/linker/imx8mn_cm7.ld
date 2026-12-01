/* Cortex-M7 firmware (prox), embedded in the A53 image and copied to _M7_REGION (DDR) by the A53s.
 *
 * As MP2's M33 (stm32mp2xx_cm33.ld): the whole image (vectors, code, rodata, data) is one contiguous block, so the
 * A53s can copy it as a flat binary. .bss is NOLOAD (not in the binary); the heap is the space above it. The
 * stack is in the DTCM (the M7's fastest memory). The A53s point the M7's boot vectors (in its ITCM) at the vector
 * table here (mdrivlib target/imx8mn_cm7/boot/startup_cm7.cc).
 *
 * The addresses are in memory_prox.ld, which the A53s use too.
 */

ENTRY(Reset_Handler)

INCLUDE system/linker/memory_prox.ld

_DTCM = 0x20000000;
_DTCM_SZ = 128K;

_DMA_NC_Size = 0x100000;	/* A whole 1MB, so the MPU region boundaries stay simple */
_sdma_nc = _M7_REGION_END - _DMA_NC_Size;

SECTIONS
{
	.isr_vector _M7_REGION :
	{
		KEEP(*(.isr_vector))
	}

	.text :
	{
		. = ALIGN(4);
		*(.text)
		*(.text*)
		*(.glue_7)
		*(.glue_7t)
		*(.eh_frame)
		KEEP (*(.init))
		KEEP (*(.fini))
		. = ALIGN(4);
	}

	.rodata :
	{
		. = ALIGN(4);
		*(.rodata)
		*(.rodata*)
		. = ALIGN(4);
	}

	.ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) }
	.ARM : {
		__exidx_start = .;
		*(.ARM.exidx*)
		__exidx_end = .;
	}

	.preinit_array :
	{
		PROVIDE_HIDDEN (__preinit_array_start = .);
		KEEP (*(.preinit_array*))
		PROVIDE_HIDDEN (__preinit_array_end = .);
	}
	.init_array :
	{
		PROVIDE_HIDDEN (__init_array_start = .);
		KEEP (*(SORT(.init_array.*)))
		KEEP (*(.init_array*))
		PROVIDE_HIDDEN (__init_array_end = .);
	}
	.fini_array :
	{
		PROVIDE_HIDDEN (__fini_array_start = .);
		KEEP (*(SORT(.fini_array.*)))
		KEEP (*(.fini_array*))
		PROVIDE_HIDDEN (__fini_array_end = .);
	}

	/* .data is part of the flat image (LMA == VMA): startup doesn't copy it */
	.data :
	{
		. = ALIGN(4);
		_sdata = .;
		*(.data)
		*(.data*)
		. = ALIGN(4);
		_edata = .;
	}
	_image_end = .;

	.bss (NOLOAD) :
	{
		. = ALIGN(4);
		__bss_start__ = .;
		*(.bss)
		*(.bss*)
		*(COMMON)
		. = ALIGN(4);
		__bss_end__ = .;
	}

	/* Not zeroed at startup */
	.noinit (NOLOAD) :
	{
		. = ALIGN(4);
		*(.noinit)
		*(.noinit*)
		. = ALIGN(4);
		_enoinit = .;
	}

	/* Non-cacheable memory for DMA (the SD card's ADMA descriptors, USB), at the top of the region. system_init()
	   makes it non-cacheable in the MPU and zeroes it. */
	.dma_nc _sdma_nc (NOLOAD) :
	{
		*(.dma_nc)
		*(.dma_nc*)
		*(.noncachable)
		*(.noncachable*)
		*(NonCacheable)
		_edma_nc = .;
	}

	/* Heap: from the end of .noinit up to the DMA memory */
	_sheap = ALIGN(_enoinit, 8);
	end = _sheap;
	_eheap = _sdma_nc;

	/* Stack: the DTCM */
	.stack _DTCM (NOLOAD) :
	{
		. += _DTCM_SZ;
	}
	__StackTop = _DTCM + _DTCM_SZ;

	/* Memory shared with the A53s (see the A53 linker script): only the index of pointers is linked here, at the
	   same fixed address as on the A53s. */
	.sharedmemindex _SHAREDMEM (NOLOAD) :
	{
		KEEP(*(.sharedmemindex))
		KEEP(*(.sharedmemindex*))
	}

	.ARM.attributes 0 : { *(.ARM.attributes) }
}

ASSERT(_sheap <= _eheap, "M7 image + .bss don't fit in _M7_REGION")
ASSERT(_edma_nc <= _M7_REGION_END, ".dma_nc is bigger than _DMA_NC_Size")
