/* prox's memory map (i.MX8M Nano): the one place its fixed addresses are set (MP2's is memory_mp2.ld). The linker
   scripts (imx8mn_ca53.ld, imx8mn_cm7.ld) INCLUDE it, and src/prox-stubs/ld.h brings it into C and C++.

   DDR: 0x40000000-0xBFFFFFFF on the 8MNANOLPD4-EVK (2GB). U-Boot loads the A53 image (TFTP or from the SD card)
   to _A53_IMAGE and jumps to it ("go"). U-Boot itself is at the top of DDR, and isn't needed after that. TF-A
   (BL31) is in OCRAM. 0x56000000-0x57FFFFFF is reserved for OP-TEE (TZASC: non-secure accesses fault), if the boot
   image has it, so nothing is there. */

/* The A53 image: code, constants, data, bss, the non-cacheable section, stacks. Loaded and run in place.
   0x40480000 is where U-Boot's booti puts a Linux kernel, so it's free while U-Boot runs. */
_A53_IMAGE		= 0x40480000;
_A53_IMAGE_END	= 0x56000000;
_A53_IMAGE_SZ	= _A53_IMAGE_END - _A53_IMAGE;

/* Size of .symlist, the table of symbols plugins can use, in the A53 image (src/dynload/host_sym_list.hh) */
_A53_SYMS_SZ	= 1M;

/* The A53s' heap */
_A53_HEAP		= 0x58000000;
_A53_HEAP_SZ	= 640M;
_A53_HEAP_END	= 0x80000000;

/* 0x80000000-0x80FFFFFF (16MB, where Linux device trees reserve the M7's memory) is set up by the boot firmware so
   that other bus masters can't use it: the uSDHC's DMA and the debugger's memory port can't read or write it,
   though the A53s can write it and the M7 can use it. So nothing is there: a DMA into the M7's memory would be
   lost. (Measured on the 8MNANOLPD4-EVK with NXP's boot image; 0x81000000 and up are normal.) */
_RESERVED_DDR		= 0x80000000;
_RESERVED_DDR_END	= 0x82000000;

/* The M7's memory: code, data, heap at the bottom, DMA memory at the top; its stack is in its DTCM. The A53s copy
   the M7 image here (src/core_a53/copro.hh). In the Cortex-M7's default "external RAM" region
   (0x60000000-0x9FFFFFFF: cacheable, executable). */
_M7_REGION		= 0x88000000;
_M7_REGION_SZ	= 32M;
_M7_REGION_END	= 0x8A000000;

/* Memory shared by the A53s and the M7: non-cacheable on both (the A53s' MMU, the M7's MPU).
   Starts with .sharedmemindex (the pointers to the shared objects, at a fixed address both cores link) and the
   inter-core hardware emulation (_INTERCORE_HW: mdrivlib's target/imx8mn/drivers/intercore_hw.hh), followed by
   .sharedmem (the objects). Every buffer the A53s ask the M7 to read a file into (or write one from) must be in
   here. */
_SHAREDMEM		= 0x82000000;
_SHAREDMEM_SZ	= 32M;
_SHAREDMEM_END	= 0x84000000;
_INTERCORE_HW	= _SHAREDMEM + 0x800;

/* Non-cacheable memory for DMA buffers (audio). A53s only. */
_DMABUF			= 0x84000000;
_DMABUF_SZ		= 2M;
_DMABUF_END		= 0x84200000;

/* Display framebuffers */
_FRAMEBUF		= 0x86000000;
_FRAMEBUF_SZ	= 32M;
_FRAMEBUF_END	= 0x88000000;



ASSERT(_A53_HEAP + _A53_HEAP_SZ == _A53_HEAP_END, "_A53_HEAP + _A53_HEAP_SZ != _A53_HEAP_END")
ASSERT(_M7_REGION + _M7_REGION_SZ == _M7_REGION_END, "_M7_REGION + _M7_REGION_SZ != _M7_REGION_END")
ASSERT(_SHAREDMEM + _SHAREDMEM_SZ == _SHAREDMEM_END, "_SHAREDMEM + _SHAREDMEM_SZ != _SHAREDMEM_END")
ASSERT(_DMABUF + _DMABUF_SZ == _DMABUF_END, "_DMABUF + _DMABUF_SZ != _DMABUF_END")
ASSERT(_FRAMEBUF + _FRAMEBUF_SZ == _FRAMEBUF_END, "_FRAMEBUF + _FRAMEBUF_SZ != _FRAMEBUF_END")

ASSERT(_A53_IMAGE_END <= 0x56000000 && _A53_HEAP >= 0x58000000, "Memory regions overlap OP-TEE's")
ASSERT(_A53_HEAP_END <= _RESERVED_DDR && _RESERVED_DDR_END <= _SHAREDMEM && _SHAREDMEM_END <= _DMABUF &&
	   _DMABUF_END <= _FRAMEBUF && _FRAMEBUF_END <= _M7_REGION && _M7_REGION_END <= 0xA0000000,
	   "prox memory regions overlap, or leave the M7's executable DDR (0x60000000-0x9FFFFFFF)")

/* The A53s' MMU maps these in 2MB blocks (src/core_a53/mmu.cc) */
ASSERT(_SHAREDMEM % 2M == 0 && _SHAREDMEM_SZ % 2M == 0, "_SHAREDMEM must be whole 2MB blocks")
ASSERT(_DMABUF % 2M == 0 && _DMABUF_SZ % 2M == 0, "_DMABUF must be whole 2MB blocks")

/* The M7's MPU regions are naturally aligned powers of 2 */
ASSERT(_M7_REGION % _M7_REGION_SZ == 0, "_M7_REGION must be aligned to its size")
ASSERT(_SHAREDMEM % _SHAREDMEM_SZ == 0, "_SHAREDMEM must be aligned to its size")
