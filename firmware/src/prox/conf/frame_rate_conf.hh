#pragma once

// MP2's M33 interrupts on the SAI frame clock (LRCLK) pin to fill the param blocks one frame at a time. On the
// i.MX8MN the SAI's frame sync pad can't also be a GPIO input.
// TODO: how the M7 paces the controls (see src/core_m7/README.md).
