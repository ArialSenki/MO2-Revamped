// MO2 Revamped: selfupdaterbeta18_test is selfupdater_test built as the beta 18 that is
// published (not shipped), to check what its users are told when 2.0.0 comes out. This
// header, force-included by coverage.ps1 into every translation unit, takes
// revampedversion.h's place.
#pragma once

#define REVAMPEDVERSION_H
#define MO2R_VERSION_STRING "1.1.0-beta.18"

#define SELFUPDATER_BETA18
#define SELFUPDATER_TEST_NAME "selfupdaterbeta18_test"
