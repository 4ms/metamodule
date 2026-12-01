// The Cortex-M7 firmware binary (built by the core_m7 ExternalProject), embedded in the A53 image. The A53s copy it
// to _M7_REGION (system/linker/memory_prox.ld) and start the M7 (see copro.hh).
	.section .rodata.m7_firmware, "a"
	.balign 16
	.global m7_firmware
m7_firmware:
	.incbin M7_FIRMWARE_BIN
	.global m7_firmware_end
m7_firmware_end:
