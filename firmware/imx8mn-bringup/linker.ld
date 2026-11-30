/* Linker script template for the i.MX8MN A53 (EL1, non-secure). Copy into your project and edit.

   DDR on the 8MNANOLPD4-EVK: 0x40000000-0xBFFFFFFF. Avoid:
   - 0x56000000-0x57FFFFFF: OP-TEE (if the boot image has it); unmapped in templates/mmu_ca53.cc
   - the top of DDR: U-Boot relocates itself there, so stay clear of it if you load with U-Boot.
   0x40480000 is where U-Boot's booti puts a Linux kernel, so it's free while U-Boot runs. */

OUTPUT_FORMAT(elf64-littleaarch64)
OUTPUT_ARCH(aarch64)

ENTRY(_Reset)

MEMORY
{
    /* One region, so the .bin has no gaps (code, then data, bss, stacks and heap) */
    DDR (rwx) : ORIGIN = 0x40480000, LENGTH = 128M
}
REGION_ALIAS("ROM", DDR);
REGION_ALIAS("RAM", DDR);

SECTIONS
{
    .text : {
        KEEP(*(.text.boot))     /* _Reset first */
        . = ALIGN(2048);
        KEEP(*(.vector_table))
        *(.text)
        *(.text*)
        KEEP (*(.init))
        KEEP (*(.fini))
        . = ALIGN(8);
    } > ROM

    .rodata : {
        . = ALIGN(8);
        *(.rodata)
        *(.rodata*)
        . = ALIGN(8);
    } > ROM

    .preinit_array : {
        . = ALIGN(8);
        PROVIDE_HIDDEN (__preinit_array_start = .);
        KEEP (*(.preinit_array*))
        PROVIDE_HIDDEN (__preinit_array_end = .);
    } > ROM

    .init_array : {
        . = ALIGN(8);
        PROVIDE_HIDDEN (__init_array_start = .);
        KEEP (*(SORT(.init_array.*)))
        KEEP (*(.init_array*))
        PROVIDE_HIDDEN (__init_array_end = .);
    } > ROM

    .fini_array : {
        . = ALIGN(8);
        PROVIDE_HIDDEN (__fini_array_start = .);
        KEEP (*(SORT(.fini_array.*)))
        KEEP (*(.fini_array*))
        PROVIDE_HIDDEN (__fini_array_end = .);
    } > ROM

    /* .data is linked and loaded in place (the debugger or loader writes it there: no copy at startup) */
    .data : {
        . = ALIGN(8);
        _data_start = .;
        *(.data)
        *(.data*)
        . = ALIGN(8);
        _data_end = .;
    } > RAM

    /* 8-byte aligned: startup_ca53.s clears it with the MMU off */
    .bss (NOLOAD) : {
        . = ALIGN(16);
        _bss_start = .;
        *(.bss)
        *(.bss*)
        *(COMMON)
        . = ALIGN(16);
        _bss_end = .;
    } > RAM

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
    } > RAM

    .stacks (NOLOAD) : {
        . = ALIGN(16);
        _stack_start = .;
        . += 1M;
        _stack_end = .;

        _cpu1_stack_start = .;
        . += 1M;
        _cpu1_stack_end = .;

        _cpu2_stack_start = .;
        . += 1M;
        _cpu2_stack_end = .;

        _cpu3_stack_start = .;
        . += 1M;
        _cpu3_stack_end = .;
    } > RAM

    /* The rest of RAM is the heap (_sbrk) */
    .heap (NOLOAD) : {
        . = ALIGN(16);
        _heap_start = .;
        end = .;
        _end = .;
    } > RAM
    _heap_end = ORIGIN(RAM) + LENGTH(RAM);
}
