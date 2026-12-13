// soc/soc_caps.h shim - SoC capability flags for the synthetic "windows" target.
// No DAC (matches the C6/S3): objects.c compiles its no-DAC AnalogOutput path, so
// `out` mirrors the effective command instead of a 0..255 DAC code.
#pragma once

#define SOC_DAC_SUPPORTED 0
