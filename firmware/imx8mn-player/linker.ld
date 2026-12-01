/* i.MX8MN A53 headless player: one region of DDR, loaded by U-Boot (tftp/fatload) or a debugger.

   0x40480000 is where U-Boot's booti puts a Linux kernel, so it's free while U-Boot runs. The region
   ends below 0x56000000, where OP-TEE would be if the boot image had it (see imx8mn-bringup/mmu.cc).
   U-Boot relocates itself to the top of DDR (0xBxxxxxxx), out of the way. */

OUTPUT_FORMAT(elf64-littleaarch64)
OUTPUT_ARCH(aarch64)

ENTRY(_Reset)

MEMORY
{
    DDR (rwx) : ORIGIN = 0x40480000, LENGTH = 0x56000000 - 0x40480000
}

SECTIONS
{
    .text : {
        KEEP(*(.text.boot))     /* _Reset first */
        . = ALIGN(2048);
        KEEP(*(.vector_table))
        /* What plugins can use, though the player doesn't, as MP2 keeps it (system/linker/stm32mp2xx_ca35.ld).
           Before *(.text*): an input section goes where the first pattern that matches it says. */
        KEEP(*vcv_plugin*:(.text*))
        KEEP(*jansson*:(.text*))
        KEEP(*pffft*:(.text*))
        KEEP(*nanovg*:(.text*))         /* (MP2's is in its vcv_plugin library) */
        KEEP(*system.cc.obj(.text*))    /* newlib's lock functions (system.cc), which plugins import */
        *(.text)
        *(.text*)
        KEEP (*(.init))
        KEEP (*(.fini))
        . = ALIGN(8);
    } > DDR

    .rodata : {
        . = ALIGN(8);
        /* Vtables and typeinfo of the plugin API classes, which plugins import even when the player doesn't
           use them (each is in its own COMDAT section, which --gc-sections drops if unused), as on MP2 */
        KEEP(*vcv_plugin*:(.rodata._ZTV* .rodata._ZTI* .rodata._ZTS*))
        *(.rodata)
        *(.rodata*)
        *(.gcc_except_table*)
        . = ALIGN(8);
    } > DDR

    /* The names and addresses of the symbols plugins can use (src/dynload/host_sym_list.hh), filled in
       after linking (find_syms.py, see CMakeLists.txt), as on MP2. Fixed size, so filling it in moves nothing. */
    .symlist : {
        . = ALIGN(8);
        _A7_SYMS = .;
        BYTE(0)
        . = _A7_SYMS + 1M;
        _A7_SYMS_END = .;
    } > DDR

    /* C++ exceptions: the unwind tables, registered by system/eh_frame_aarch64.cc (no crtbegin.o).
       The zero word that crtend.o would provide terminates them. */
    .eh_frame : {
        . = ALIGN(8);
        __eh_frame_start = .;
        KEEP(*(.eh_frame))
        LONG(0)
    } > DDR

    .preinit_array : {
        . = ALIGN(8);
        PROVIDE_HIDDEN (__preinit_array_start = .);
        KEEP (*(.preinit_array*))
        PROVIDE_HIDDEN (__preinit_array_end = .);
    } > DDR

    .init_array : {
        . = ALIGN(8);
        PROVIDE_HIDDEN (__init_array_start = .);
        KEEP (*(SORT(.init_array.*)))
        KEEP (*(.init_array*))
        PROVIDE_HIDDEN (__init_array_end = .);
    } > DDR

    .fini_array : {
        . = ALIGN(8);
        PROVIDE_HIDDEN (__fini_array_start = .);
        KEEP (*(SORT(.fini_array.*)))
        KEEP (*(.fini_array*))
        PROVIDE_HIDDEN (__fini_array_end = .);
    } > DDR

    /* Linked and loaded in place: no copy at startup */
    .data : {
        . = ALIGN(8);
        _data_start = .;
        *(.data)
        *(.data*)
        . = ALIGN(8);
        _data_end = .;
    } > DDR

    .bss (NOLOAD) : {
        . = ALIGN(16);
        _bss_start = .;
        *(.bss)
        *(.bss*)
        *(COMMON)
        . = ALIGN(16);
        _bss_end = .;
    } > DDR

    /* Mapped non-cacheable (mmu.cc): for memory a DMA master reads or writes while the CPU does,
       such as DMA descriptor tables. 2MB-aligned, the MMU's block size, or empty. Zeroed by mmu.cc. */
    .noncachable (NOLOAD) : {
        . = ALIGN(2M);
        _noncachable_start = .;
        *(.noncachable)
        *(.noncachable*)
        *(NonCacheable)     /* MCUX drivers' AT_NONCACHEABLE_SECTION() */
        . = ALIGN(2M);
        _noncachable_end = .;
    } > DDR

    .stacks (NOLOAD) : {
        . = ALIGN(16);
        _stack_start = .;
        . += 4M;
        _stack_end = .;
        _cpu1_stack_start = .;
        . += 4M;
        _cpu1_stack_end = .;
        _cpu2_stack_start = .;
        . += 4M;
        _cpu2_stack_end = .;
        _cpu3_stack_start = .;
        . += 4M;
        _cpu3_stack_end = .;
    } > DDR

    .heap (NOLOAD) : {
        . = ALIGN(16);
        _heap_start = .;
        end = .;
        _end = .;
    } > DDR
    _heap_end = ORIGIN(DDR) + LENGTH(DDR);
}
