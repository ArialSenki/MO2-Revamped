// MO2 Revamped: selfupdaterdev_test is selfupdater_test built as a development version
// (not shipped): this header, force-included by coverage.ps1 into every translation unit,
// takes revampedversion.h's place with a development version number.
#pragma once

#define REVAMPEDVERSION_H
#define MO2R_VERSION_STRING "1.1.0-dev.3"

#define SELFUPDATER_DEV
#define SELFUPDATER_TEST_NAME "selfupdaterdev_test"
