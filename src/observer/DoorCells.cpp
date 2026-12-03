// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "DoorCells.h"

#include "../map/ExitDirection.h"
#include "../map/RoomHandle.h"

std::vector<DoorCell> resolveDoorCells(const Map &map,
                                       const DoorTracker &tracker,
                                       const DoorChange &change)
{
    const RoomHandle room = map.findRoomHandle(change.room);
    if (!room.exists()) {
        return {};
    }

    // The other half of this door, if the map has one.
    std::optional<RoomHandle> other;
    ExitDirEnum otherDir = ExitDirEnum::UNKNOWN;
    const auto &exit = room.getExit(change.dir);
    if (exit.exitIsDoor() && exit.getOutgoingSet().size() == 1) {
        const RoomHandle target = map.findRoomHandle(exit.getOutgoingSet().first());
        const ExitDirEnum back = opposite(change.dir);
        if (target.exists() && back != ExitDirEnum::UNKNOWN) {
            const auto &reverse = target.getExit(back);
            if (reverse.exitIsDoor() && reverse.getOutgoingSet().size() == 1
                && reverse.getOutgoingSet().first() == room.getId()) {
                other = target;
                otherDir = back;
            }
        }
    }
    if (!other) {
        return {DoorCell{room.getPosition(), change.dir, change.state, change.animate}};
    }

    // The side just observed is by construction the newest. A side that expired has no entry, so
    // the other side's fresh observation, if any, keeps the door.
    auto state = tracker.get(change.room, change.dir);
    if (!state) {
        state = tracker.get(other->getServerId(), otherDir);
    }
    return {DoorCell{room.getPosition(), change.dir, state, change.animate},
            DoorCell{other->getPosition(), otherDir, state, change.animate}};
}
