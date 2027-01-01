// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdlib>
#include "common/assert.h"
void AssertFailSoftImpl() {}
void AssertFatalImpl() { std::_Exit(3); }
