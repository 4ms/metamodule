#pragma once

// MP2's patch and settings flash (16MB NOR on OCTOSPI1). On the i.MX8MN the NOR flash would be on FlexSPI.
// TODO: prox has no NOR flash driver yet: prox-stubs/drivers/qspi_flash_driver.hh keeps the patch volume in RAM.
struct NoFlashConf {};
constexpr NoFlashConf qspi_patchflash_conf{};
