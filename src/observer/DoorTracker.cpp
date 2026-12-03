// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "DoorTracker.h"

#include "../map/ExitDirection.h"

#include <QString>

namespace { // anonymous

// Same fields as MumeXmlParser::parseGmcpRoomInfo: an exit with a "name" is a door, which is
// open unless its "flags" say "closed" or "broken".
NODISCARD std::optional<DoorObservationEnum> doorOf(const JsonObj &exit)
{
    if (!exit.getString("name")) {
        return std::nullopt;
    }
    DoorObservationEnum state = DoorObservationEnum::OPEN;
    if (const auto flags = exit.getArray("flags")) {
        for (const JsonValue &flag : *flags) {
            const auto name = flag.getString();
            if (!name) {
                continue;
            }
            if (*name == "broken") {
                state = DoorObservationEnum::BROKEN;
            } else if (*name == "closed" && state != DoorObservationEnum::BROKEN) {
                state = DoorObservationEnum::CLOSED;
            }
        }
    }
    return state;
}

} // namespace

std::vector<DoorChange> DoorTracker::receive(const GmcpMessage &msg)
{
    if (msg.isRoomUpdateExits()) {
        return receiveUpdate(msg);
    }
    std::vector<DoorChange> changes;
    if (!msg.isRoomInfo()) {
        return changes;
    }
    const auto &doc = msg.getJsonDocument();
    const auto obj = doc ? doc->getObject() : std::nullopt;
    if (!obj) {
        return changes;
    }
    const auto id = obj->getInt("id");
    const auto exits = obj->getObject("exits");
    if (!id || *id < 1 || !exits) {
        return changes;
    }
    const ServerRoomId room{static_cast<uint32_t>(*id)};
    // Animating needs a state we saw before, in this very room: a room entered just now has
    // only its first look.
    const bool wasHere = m_lastRoom == room;
    m_lastRoom = room;

    for (const ExitDirEnum dir : ALL_EXITS_NESWUD) {
        const char key[2] = {lowercaseDirection(dir)[0], '\0'};
        const auto exit = exits->getObject(QString::fromLatin1(key));
        const auto state = exit ? doorOf(*exit) : std::nullopt;
        if (state) {
            observe(room, dir, *state, wasHere, changes);
        }
    }
    return changes;
}

void DoorTracker::observe(const ServerRoomId room,
                          const ExitDirEnum dir,
                          const DoorObservationEnum state,
                          const bool canAnimate,
                          std::vector<DoorChange> &changes)
{
    const auto now = m_now();
    const auto k = std::make_pair(room.asUint32(), dir);
    const auto it = m_doors.find(k);
    const bool fresh = it != m_doors.end() && now - it->second.seen < DOOR_TTL;
    const bool animate = canAnimate && fresh && it->second.state != state;
    m_doors[k] = Entry{state, now};
    // Every sighting is reported, even of an unchanged state: the two halves of a door are
    // observed separately, and seeing this side again must put the door back on this side's
    // state when the other side was seen more recently. Applying an unchanged state is a
    // no-op for the canvas.
    changes.push_back(DoorChange{room, dir, state, animate});
}

// Room.UpdateExits: sent while we stand in a room when its exits change state, such as a door
// being opened or closed. It names no room (it is the one of the last Room.Info) and lists only
// the exits that changed, in the shape of Room.Info's "exits". An exit that was removed is
// `false`; one that is no longer a door has no name.
std::vector<DoorChange> DoorTracker::receiveUpdate(const GmcpMessage &msg)
{
    std::vector<DoorChange> changes;
    const auto &doc = msg.getJsonDocument();
    const auto exits = doc ? doc->getObject() : std::nullopt;
    if (!exits || !m_lastRoom) {
        return changes;
    }
    const ServerRoomId room = *m_lastRoom;
    for (const ExitDirEnum dir : ALL_EXITS_NESWUD) {
        const char key[2] = {lowercaseDirection(dir)[0], '\0'};
        const QString name = QString::fromLatin1(key);
        const auto exit = exits->getObject(name);
        if (const auto state = exit ? doorOf(*exit) : std::nullopt) {
            observe(room, dir, *state, true, changes);
        } else if (exit || exits->getBool(name).has_value()) {
            // Removed, or no longer a door: forget it, the map's own look applies again.
            if (m_doors.erase(std::make_pair(room.asUint32(), dir)) != 0) {
                changes.push_back(DoorChange{room, dir, std::nullopt, false});
            }
        }
    }
    return changes;
}

std::vector<DoorChange> DoorTracker::expire()
{
    std::vector<DoorChange> changes;
    const auto now = m_now();
    for (auto it = m_doors.begin(); it != m_doors.end();) {
        if (now - it->second.seen >= DOOR_TTL) {
            changes.push_back(
                DoorChange{ServerRoomId{it->first.first}, it->first.second, std::nullopt, false});
            it = m_doors.erase(it);
        } else {
            ++it;
        }
    }
    return changes;
}

std::optional<DoorObservationEnum> DoorTracker::get(const ServerRoomId room,
                                                    const ExitDirEnum dir) const
{
    const auto it = m_doors.find(std::make_pair(room.asUint32(), dir));
    if (it == m_doors.end() || m_now() - it->second.seen >= DOOR_TTL) {
        return std::nullopt;
    }
    return it->second.state;
}

std::vector<DoorChange> DoorTracker::reset()
{
    std::vector<DoorChange> changes;
    for (const auto &[k, entry] : m_doors) {
        changes.push_back(DoorChange{ServerRoomId{k.first}, k.second, std::nullopt, false});
    }
    m_doors.clear();
    m_lastRoom.reset();
    return changes;
}
