// The Cortex-M7 firmware (core_m7, built by its ExternalProject: see CMakeLists.txt), embedded in the player's
// image. m7.cc loads it to the M7's ITCM and starts it, as MP2's A35 does its M33 firmware (src/core_a35).
	.section .rodata.m7_firmware, "a"
	.balign 16
	.global m7_firmware
m7_firmware:
	.incbin M7_FIRMWARE_BIN
	.global m7_firmware_end
m7_firmware_end:
