#pragma once

#include "../../src/control/apc_grid.h"

namespace aloop {

ApcGrid::StationDials ApcGrid::restingDials() { return {}; }
bool ApcGrid::stationSounds(FxBank) const { return false; }

}
