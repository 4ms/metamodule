PRESET ?= full

# Detect MinGW and use Make
ifdef SYSTEMROOT
GEN := "Unix Makefiles"
else
GEN := Ninja
endif

all:
	cmake --build --preset ${PRESET} 

configure:
	cmake --fresh --preset ${PRESET} -G ${GEN} -DLOG_LEVEL=DEBUG -DSUPPRESS_HIL_MESSAGES=ON

# Auto-complete these targets:
bootloader tests dep_tests simulate gen_minblep flash-bootloader-sd flash-app-sd flash-dfu jprog jprog-assets flash-t32 flash-t32-assets flash-openocd flash-openocd-assets debug attach start-jlinkgdb start-openocd flash_loader flash_loader_dfu new-api-sym-list:
	cmake --build --preset ${PRESET} -- $(MAKECMDGOALS)

# prox (i.MX8M Nano, on p1): build, then reset the board and run main.bin (flashing/jflash-imx.py)
IMX_PRESET ?= prox
jflash-imx:
	cmake --build --preset ${IMX_PRESET} -- jflash-imx

# The same with TRACE32 (flashing/flash-imx-t32.py)
flash-imx-t32:
	cmake --build --preset ${IMX_PRESET} -- flash-imx-t32

imx:
	cmake --build --preset ${IMX_PRESET}

# Forward any other arguments
%:
	cmake --build --preset ${PRESET} -- $(MAKECMDGOALS)

.PHONY: jflash-imx flash-imx-t32 configure all bootloader tests dep_tests simulate gen_minblep flash-bootloader-sd flash-app-sd flash-dfu jprog jprog-assets flash-t32 flash-t32-assets flash-openocd flash-openocd-assets debug attach start-jlinkgdb start-openocd flash_loader flash_loader_dfu new-api-sym-list
