#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/macros.h"
#include "../map/ExitDirection.h"
#include "../map/roomid.h"
#include "../proxy/GmcpMessage.h"

#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// What the server last told the character about a door. Session state only: it is never saved,
// and an entry expires DOOR_TTL after it was last observed, because doors reset on their own.
enum class NODISCARD DoorObservationEnum { CLOSED, OPEN, BROKEN };

struct NODISCARD DoorChange final
{
    ServerRoomId room;
    ExitDirEnum dir = ExitDirEnum::UNKNOWN;
    // nullopt: the observation expired, the door is back to whatever the map says.
    std::optional<DoorObservationEnum> state;
    // True only for a live change seen while standing in the room, on a state that was fresh.
    // State learned on entry, after a stale gap, or seen for the first time snaps.
    bool animate = false;

    NODISCARD bool operator==(const DoorChange &) const = default;
};

class NODISCARD DoorTracker final
{
public:
    using Clock = std::chrono::steady_clock;
    using Now = std::function<Clock::time_point()>;
    // Doors reset every 60 minutes of real time.
    static constexpr std::chrono::minutes DOOR_TTL{60};

private:
    struct Entry final
    {
        DoorObservationEnum state = DoorObservationEnum::CLOSED;
        Clock::time_point seen;
    };
    Now m_now;
    std::map<std::pair<uint32_t, ExitDirEnum>, Entry> m_doors;
    std::optional<ServerRoomId> m_lastRoom;

    void observe(ServerRoomId room,
                 ExitDirEnum dir,
                 DoorObservationEnum state,
                 bool canAnimate,
                 std::vector<DoorChange> &changes);
    NODISCARD std::vector<DoorChange> receiveUpdate(const GmcpMessage &msg);

public:
    explicit DoorTracker(Now now = &Clock::now)
        : m_now(std::move(now))
    {}

public:
    // Learns the doors of a Room.Info or Room.UpdateExits message. Returns every door it saw, in direction order;
    // only `animate` tells a change from a repeat.
    NODISCARD std::vector<DoorChange> receive(const GmcpMessage &msg);
    // Forgets observations older than DOOR_TTL. Returns the doors that went back to unknown.
    NODISCARD std::vector<DoorChange> expire();
    // The live state, or nullopt when unknown or stale.
    NODISCARD std::optional<DoorObservationEnum> get(ServerRoomId room, ExitDirEnum dir) const;
    // Disconnect or character change: nothing observed carries over.
    NODISCARD std::vector<DoorChange> reset();
    NODISCARD size_t size() const { return m_doors.size(); }
};
