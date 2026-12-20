// MO2 Revamped: selfupdaterstable_test is selfupdater_test built as the release 2.0.0
// (not shipped): this header, force-included by coverage.ps1 into every translation unit,
// takes revampedversion.h's place.
#pragma once

#define REVAMPEDVERSION_H
#define MO2R_VERSION_STRING "2.0.0"

#define SELFUPDATER_STABLE
#define SELFUPDATER_TEST_NAME "selfupdaterstable_test"
