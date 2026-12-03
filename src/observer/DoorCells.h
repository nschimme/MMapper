#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/macros.h"
#include "../map/Map.h"
#include "../map/coordinate.h"
#include "DoorTracker.h"

#include <optional>
#include <vector>

// One side of a door as the canvas draws it.
struct NODISCARD DoorCell final
{
    Coordinate cell;
    ExitDirEnum dir = ExitDirEnum::UNKNOWN;
    std::optional<DoorObservationEnum> state;
    bool animate = false;

    NODISCARD bool operator==(const DoorCell &) const = default;
};

// A door is two exits, one in each room. The server tells us about the side we stand at, but
// the canvas draws both halves, so a change is resolved onto both cells. Both halves show the
// observed side's state, or, when that side has none left (it expired), the other side's if
// still fresh: an observation expiring on one side must not erase a newer one on the other.
// A one-way exit, a reverse exit that is not a door, or an exit with several targets has no
// other half, and only the observed cell is returned.
NODISCARD std::vector<DoorCell> resolveDoorCells(const Map &map,
                                                 const DoorTracker &tracker,
                                                 const DoorChange &change);
