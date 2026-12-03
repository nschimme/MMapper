// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "ExplorerVisibility.h"

#include "../global/progresscounter.h"
#include "Change.h"
#include "ChangeList.h"
#include "ChangeTypes.h"
#include "RawExit.h"
#include "RawRoom.h"
#include "RoomHandle.h"
#include "World.h"
#include "infomark.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

namespace {
NODISCARD bool isFound(const RoomHandle &room, const ExitDirEnum dir, const DiscoveredExits &found)
{
    const ServerRoomId id = room.getServerId();
    return id != INVALID_SERVER_ROOMID && found.contains(DiscoveredExit{id, dir});
}
} // namespace

bool isEffectiveExit(const Map &map,
                     const RoomHandle &room,
                     const ExitDirEnum dir,
                     const DiscoveredExits &discovered)
{
    const RawExit &exit = room.getExit(dir);
    if (!exit.exitIsExit()) {
        return false;
    }
    if (!exit.doorIsHidden()) {
        return true;
    }
    if (isFound(room, dir, discovered)) {
        return true;
    }

    // The other side of the same secret door: a found hidden exit that leads back here.
    const ExitDirEnum back = opposite(dir);
    for (const RoomId targetId : exit.getOutgoingSet()) {
        const RoomHandle target = map.findRoomHandle(targetId);
        if (!target.exists()) {
            continue;
        }
        const RawExit &reverse = target.getExit(back);
        if (reverse.getOutgoingSet().contains(room.getId()) && isFound(target, back, discovered)) {
            return true;
        }
    }
    return false;
}

ExplorerVisibility computeExplorerVisibility(const ExplorerVisibilityInput &in)
{
    const Map &map = in.map;
    ExplorerVisibility result;

    // Not hidden: reachable without an undiscovered secret exit. Same walk as the base map
    // export, which drops every hidden exit; here a found one counts as open.
    const RoomIdSet baseRooms = map.getWorld().findBaseMapRooms(
        [&map, &in](const RawRoom &raw, const ExitDirEnum dir) {
            return !raw.getExit(dir).exitIsNoMatch()
                   && isEffectiveExit(map, map.getRoomHandle(raw.getId()), dir, in.discoveredExits);
        });
    result.baseMapFound = !baseRooms.empty();

    map.getRooms().for_each([&](const RoomId id) {
        const RoomHandle room = map.getRoomHandle(id);
        if (in.currentRoom == id) {
            result.visible.insert(id);
            return;
        }
        // Temporary rooms are guesses made while mapping; they never prove discovery.
        if (room.isTemporary()) {
            return;
        }
        const ServerRoomId serverId = room.getServerId();
        const bool known = (serverId == INVALID_SERVER_ROOMID) ? in.placedRooms.contains(id)
                                                               : in.known.contains(serverId);
        if (known || baseRooms.contains(id)) {
            result.visible.insert(id);
            if (!known) {
                result.undiscoveredBase.insert(id);
            }
        }
    });

    // Frontier uses outgoing effective exits of visible rooms only: an exit from an unknown
    // room into a known one says nothing about the unknown room.
    for (const RoomId id : result.visible) {
        const RoomHandle room = map.getRoomHandle(id);
        for (const ExitDirEnum dir : ALL_EXITS_NESWUD) {
            if (!isEffectiveExit(map, room, dir, in.discoveredExits)) {
                continue;
            }
            for (const RoomId targetId : room.getExit(dir).getOutgoingSet()) {
                if (result.visible.contains(targetId)) {
                    continue;
                }
                const RoomHandle target = map.findRoomHandle(targetId);
                if (target.exists() && !target.isTemporary()) {
                    result.frontier.insert(targetId);
                }
            }
        }
    }
    return result;
}

ExplorerView ExplorerView::makeActive(std::shared_ptr<const ExplorerVisibility> base,
                                      const Map &map,
                                      const std::optional<RoomId> current,
                                      const DiscoveredExits &discovered)
{
    ExplorerView view;
    view.m_active = true;
    view.m_base = std::move(base);
    view.m_current = current;
    if (!current) {
        return view;
    }
    const RoomHandle room = map.findRoomHandle(*current);
    if (!room.exists()) {
        return view;
    }
    // The current room is visible, so the rooms one step beyond it are frontier.
    for (const ExitDirEnum dir : ALL_EXITS_NESWUD) {
        if (!isEffectiveExit(map, room, dir, discovered)) {
            continue;
        }
        for (const RoomId targetId : room.getExit(dir).getOutgoingSet()) {
            const RoomHandle target = map.findRoomHandle(targetId);
            if (target.exists() && !target.isTemporary()) {
                view.m_currentFrontier.insert(targetId);
            }
        }
    }
    return view;
}

bool ExplorerView::shows(const RoomId id) const
{
    if (!m_active) {
        return true;
    }
    return m_current == id || (m_base && m_base->visible.contains(id));
}

bool ExplorerView::isUndiscoveredBase(const RoomId id) const
{
    return m_active && m_current != id && m_base && m_base->undiscoveredBase.contains(id);
}

bool ExplorerView::isFrontier(const RoomId id) const
{
    if (!m_active || shows(id)) {
        return false;
    }
    return m_currentFrontier.contains(id) || (m_base && m_base->frontier.contains(id));
}

Map hideUndiscoveredExits(const Map &map, const DiscoveredExits &discovered)
{
    // Decide everything against the original map first: whether an exit counts as found can
    // depend on the other side of the same door.
    ChangeList changes;
    map.getRooms().for_each([&](const RoomId id) {
        const RoomHandle room = map.getRoomHandle(id);
        for (const ExitDirEnum dir : ALL_EXITS_NESWUD) {
            const RawExit &exit = room.getExit(dir);
            if (exit.exitIsExit() && exit.doorIsHidden()
                && !isEffectiveExit(map, room, dir, discovered)) {
                changes.add(Change{exit_change_types::NukeExit{id, dir, WaysEnum::OneWay}});
            }
        }
    });
    if (changes.empty()) {
        return map;
    }
    ProgressCounter pc;
    return map.apply(pc, changes).map;
}

bool exploreExitsOnlyReveal(const std::shared_ptr<const DiscoveredExits> &before,
                            const std::shared_ptr<const DiscoveredExits> &after)
{
    if (!after) {
        return true; // not exploring (anymore): nothing is hidden
    }
    if (!before) {
        return false; // starting to explore hides secrets
    }
    return std::includes(after->begin(), after->end(), before->begin(), before->end());
}

bool exploreRoomShown(const RoomIdSet *const visible, const RoomId room)
{
    return visible == nullptr || visible->contains(room);
}

bool exploreRoomInfoShown(const RoomIdSet *const visible,
                          const RoomId room,
                          const std::optional<RoomId> current)
{
    return current == room || exploreRoomShown(visible, room);
}

bool ExplorerRestriction::showsInfomark(const Map &map,
                                        const Coordinate pos1,
                                        const Coordinate pos2,
                                        const bool isText) const
{
    if (!isActive()) {
        return true;
    }
    const auto cells = infomarkCells(pos1, pos2, isText);
    if (!cells) {
        return false; // too long to check
    }
    return std::all_of(cells->begin(), cells->end(), [&](const Coordinate &c) {
        const RoomHandle room = map.findRoomHandle(c);
        return !room.exists() || showsRoom(room.getId());
    });
}

bool ExplorerRestriction::allowsStep(const Map &map,
                                     const RoomHandle &from,
                                     const ExitDirEnum dir,
                                     const RoomId to) const
{
    if (!isActive()) {
        return true;
    }
    if (!showsRoom(to)) {
        return false;
    }
    static const DiscoveredExits none;
    return isEffectiveExit(map, from, dir, discovered ? *discovered : none);
}

bool exploreConnectionShown(const RoomIdSet *const visible, const RoomId from, const RoomId to)
{
    return exploreRoomShown(visible, from) && exploreRoomShown(visible, to);
}

namespace {
NODISCARD int floorDiv(const int a, const int b)
{
    int q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) {
        --q;
    }
    return q;
}

NODISCARD Coordinate cellOf(const int x, const int y, const int z)
{
    return Coordinate{floorDiv(x, INFOMARK_SCALE), floorDiv(y, INFOMARK_SCALE), z};
}
} // namespace

std::optional<std::vector<Coordinate>> infomarkCells(const Coordinate pos1,
                                                     const Coordinate pos2,
                                                     const bool isText)
{
    if (isText) {
        return std::vector<Coordinate>{cellOf(pos1.x, pos1.y, pos1.z)};
    }

    // Sample at most half a cell apart, so no cell the segment passes through is skipped.
    constexpr long long STEP = INFOMARK_SCALE / 2;
    constexpr long long MAX_SAMPLES = 100000;
    const long long dx = static_cast<long long>(pos2.x) - pos1.x;
    const long long dy = static_cast<long long>(pos2.y) - pos1.y;
    const long long longest = std::max(std::llabs(dx), std::llabs(dy));
    const long long n = (longest + STEP - 1) / STEP;
    if (n > MAX_SAMPLES) {
        return std::nullopt;
    }

    std::set<Coordinate> seen;
    std::vector<Coordinate> cells;
    for (long long i = 0; i <= n; ++i) {
        const long long x = pos1.x + (n == 0 ? 0 : dx * i / n);
        const long long y = pos1.y + (n == 0 ? 0 : dy * i / n);
        const Coordinate c = cellOf(static_cast<int>(x), static_cast<int>(y), pos1.z);
        if (seen.insert(c).second) {
            cells.push_back(c);
        }
    }
    return cells;
}

bool exploreInfomarkShown(const RoomIdSet *const visible,
                          const Map &map,
                          const Coordinate pos1,
                          const Coordinate pos2,
                          const bool isText)
{
    if (visible == nullptr) {
        return true; // not exploring
    }
    if (visible->empty()) {
        return false; // exploring, nothing computed yet: fail closed
    }
    const auto cells = infomarkCells(pos1, pos2, isText);
    if (!cells) {
        return false; // too long to check
    }
    return std::all_of(cells->begin(), cells->end(), [&](const Coordinate &c) {
        const RoomHandle room = map.findRoomHandle(c);
        return !room.exists() || exploreRoomShown(visible, room.getId());
    });
}

bool exploreVisibleOnlyGrows(const std::shared_ptr<const RoomIdSet> &before,
                             const std::shared_ptr<const RoomIdSet> &after)
{
    if (!after) {
        return true; // not exploring (anymore): nothing is hidden
    }
    if (!before) {
        return false; // starting to explore hides rooms
    }
    for (const RoomId id : *before) {
        if (!after->contains(id)) {
            return false;
        }
    }
    return true;
}

ChangeList onlyServerIdBackfill(const ChangeList &changes)
{
    ChangeList result;
    for (const Change &change : changes.getChanges()) {
        if (change.isSetServerId()) {
            result.add(change);
        }
    }
    return result;
}

Map mapForExplorer(const Map &map, const std::shared_ptr<const DiscoveredExits> &discovered)
{
    return discovered ? hideUndiscoveredExits(map, *discovered) : map;
}
