/* The A53 app (prox). The addresses are in memory_prox.ld. Linked and loaded in place: U-Boot loads the binary
   (objcopy -O binary: from _A53_IMAGE to the end of .data) at _A53_IMAGE and jumps to its start.
   Sections as MP2's (stm32mp2xx_ca35.ld), plus .noncachable for mdrivlib's DMA descriptors. */

OUTPUT_FORMAT(elf64-littleaarch64)
OUTPUT_ARCH(aarch64)

ENTRY(_Reset)

INCLUDE system/linker/memory_prox.ld

MEMORY
{
    IMAGE (rwx)    : ORIGIN = _A53_IMAGE,	LENGTH = _A53_IMAGE_SZ
    FRAMEBUF (rw)  : ORIGIN = _FRAMEBUF,	LENGTH = _FRAMEBUF_SZ
}

SECTIONS
{
    .text : {
        KEEP(*(.text.boot))     /* _Reset first */
        . = ALIGN(2048);
        KEEP(*(.vector_table))

		/* Keep symbols that we want to export to plugin API (same as MP1 and MP2). Before *(.text*): an input
		   section goes where the first pattern that matches it says. */
		KEEP(*vcv_plugin*:(.text*))
		KEEP(*jansson*:(.text*))
		KEEP(*pffft*:(.text*))
		/* newlib's lock functions, which plugins import (system/lock_aarch64.cc) */
		KEEP(*lock_aarch64*(.text*))

        *(.text)
        *(.text*)

		KEEP (*(.init)) /* libc ctors */
		KEEP (*(.fini)) /* libc dtors */

        . = ALIGN(8);
     } > IMAGE

	.rodata :
	{
		. = ALIGN(8);
		/* Vtables and typeinfo of the plugin API classes, which plugins import even when the firmware doesn't use
		   them (see stm32mp2xx_ca35.ld) */
		KEEP(*vcv_plugin*:(.rodata._ZTV* .rodata._ZTI* .rodata._ZTS*))
		*(.rodata)
		*(.rodata*)
		*(.gcc_except_table*)
		. = ALIGN(8);
	} > IMAGE

	/* C++ exceptions: the unwind tables, registered by system/eh_frame_aarch64.cc (no crtbegin.o). The zero word
	   that crtend.o would provide terminates them. */
	.eh_frame :
	{
		. = ALIGN(8);
		__eh_frame_start = .;
		KEEP(*(.eh_frame))
		LONG(0)
	} > IMAGE

	.preinit_array :
	{
		. = ALIGN(8);
		PROVIDE_HIDDEN (__preinit_array_start = .);
		KEEP (*(.preinit_array*))
		PROVIDE_HIDDEN (__preinit_array_end = .);
		. = ALIGN(8);
	} > IMAGE

	.init_array :
	{
		. = ALIGN(8);
		PROVIDE_HIDDEN (__init_array_start = .);
		KEEP (*(SORT(.init_array.*)))
		KEEP (*(.init_array*))
		PROVIDE_HIDDEN (__init_array_end = .);
		. = ALIGN(8);
	} > IMAGE

	.fini_array :
	{
		. = ALIGN(8);
		PROVIDE_HIDDEN (__fini_array_start = .);
		KEEP (*(SORT(.fini_array.*)))
		KEEP (*(.fini_array*))
		PROVIDE_HIDDEN (__fini_array_end = .);
		. = ALIGN(8);
	} > IMAGE

	/* The names and addresses of the symbols plugins can use (see src/dynload/host_sym_list.hh), filled in after
	   linking (cmake/imx8m.cmake). Fixed size, so filling it in moves nothing. */
	.symlist :
	{
		. = ALIGN(8);
		_A7_SYMS = .;
		BYTE(0)
		. = _A7_SYMS + _A53_SYMS_SZ;
		_A7_SYMS_END = .;
	} > IMAGE

    .data :
    {
        . = ALIGN(8);
        _data_start = .;
        *(.data)
        *(.data*)
        . = ALIGN(8);
        _data_end = .;
    } > IMAGE

    .bss (NOLOAD) : {
        . = ALIGN(16);
        _bss_start = .;
        *(.bss)
        *(.bss*)
		*(COMMON)
        . = ALIGN(16);
        _bss_end = .;
    } > IMAGE

    /* Mapped non-cacheable (src/core_a53/mmu.cc): for memory a DMA master reads or writes while the CPU does, such
       as DMA descriptor tables (mdrivlib's SD card and SAI drivers). 2MB-aligned, the MMU's block size, or empty.
       Zeroed by mmu.cc. */
    .noncachable (NOLOAD) : {
        . = ALIGN(2M);
        _noncachable_start = .;
        *(.noncachable)
        *(.noncachable*)
        *(NonCacheable)     /* MCUX drivers' AT_NONCACHEABLE_SECTION() */
        . = ALIGN(2M);
        _noncachable_end = .;
    } > IMAGE

	/* Stacks: in a NOLOAD section so the linker checks they fit. Core 0 (audio, startup), core 1 (GUI), cores 2-3
	   (patch players) */
	.stacks (NOLOAD):
	{
		. = ALIGN(16);
		_stack_start = .;
		. += 16M;
		_stack_end = .;

		_cpu1_stack_start = .;
		. += 16M;
		_cpu1_stack_end = .;

		_cpu2_stack_start = .;
		. += 4M;
		_cpu2_stack_end = .;

		_cpu3_stack_start = .;
		. += 4M;
		_cpu3_stack_end = .;
	} > IMAGE

	_image_end = .;

	/* Memory shared with the M7 (_SHAREDMEM). Non-cacheable on both. Not zeroed at startup: the A53s initialize what
	   they put here. .sharedmemindex: pointers to the shared objects, at a fixed address the M7 links too, followed
	   by _INTERCORE_HW */
	.sharedmemindex _SHAREDMEM (NOLOAD) :
	{
		KEEP(*(.sharedmemindex))
		KEEP(*(.sharedmemindex*))
	}
	ASSERT(SIZEOF(.sharedmemindex) <= _INTERCORE_HW - _SHAREDMEM, ".sharedmemindex overlaps _INTERCORE_HW")

	.sharedmem (_SHAREDMEM + 0x1000) (NOLOAD) :
	{
		. = ALIGN(64);
		*(.sharedmem)
		*(.sharedmem*)
	}
	ASSERT(ADDR(.sharedmem) + SIZEOF(.sharedmem) <= _SHAREDMEM_END, ".sharedmem doesn't fit in _SHAREDMEM")

	/* DMA buffers (audio), in _DMABUF. Non-cacheable. Not zeroed at startup. */
	.dmabuf _DMABUF (NOLOAD) :
	{
		. = ALIGN(64);
		*(.dmabuf)
		*(.dmabuf*)
	}
	ASSERT(ADDR(.dmabuf) + SIZEOF(.dmabuf) <= _DMABUF_END, ".dmabuf doesn't fit in _DMABUF")

	.framebuffers (NOLOAD):
	{
		. = ALIGN(4096);
		*(.framebuffers)
		*(.framebuffers*)
	} > FRAMEBUF

	/DISCARD/ :
	{
		libc.a ( * )
		libm.a ( * )
		libgcc.a ( * )
	}
}
