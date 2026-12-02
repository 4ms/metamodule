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
bootloader tests dep_tests simulate gen_minblep flash-bootloader-sd flash-app-sd flash-dfu jprog jprog-assets flash-t32 flash-t32-assets flash-openocd flash-openocd-assets debug attach reflash start-jlinkgdb start-openocd flash_loader flash_loader_dfu new-api-sym-list:
	cmake --build --preset ${PRESET} -- $(MAKECMDGOALS)

# prox on the i.MX8M Nano EVK: build, then reset the board and run main.bin (flashing/jflash-imx.py)
IMX_PRESET ?= $(if $(filter prox%,$(PRESET)),$(PRESET),prox-evk)
jflash-imx:
	cmake --build --preset ${IMX_PRESET} -- jflash-imx

# Forward any other arguments
%:
	cmake --build --preset ${PRESET} -- $(MAKECMDGOALS)

.PHONY: jflash-imx configure all bootloader tests dep_tests simulate gen_minblep flash-bootloader-sd flash-app-sd flash-dfu jprog jprog-assets flash-t32 flash-t32-assets flash-openocd flash-openocd-assets debug attach reflash start-jlinkgdb start-openocd flash_loader flash_loader_dfu new-api-sym-list
