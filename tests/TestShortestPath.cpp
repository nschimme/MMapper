// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

// Checks that MapData::shortestPathSearch keeps an Explore-mode search out of hidden rooms and
// undiscovered secret exits. It has its own main(): the function is a static that needs no Qt
// event loop.

#include "../src/global/HideQDebug.h"
#include "../src/global/progresscounter.h"
#include "../src/global/tests.h"
#include "../src/map/Change.h"
#include "../src/map/ChangeTypes.h"
#include "../src/map/ExplorerVisibility.h"
#include "../src/map/Map.h"
#include "../src/mapdata/mapdata.h"
#include "../src/mapdata/roomfilter.h"

#include <memory>
#include <set>
#include <vector>

// RoomFilter links against these, but only a filter on flags or terrain calls them, and this
// test filters on the name. Real definitions live in AbstractParser-Commands.cpp, which drags in
// the whole parser.
#define STUB_COMMAND_NAME(T) \
    Abbrev getParserCommandName(const T) \
    { \
        return Abbrev{"stub", 1}; \
    }
STUB_COMMAND_NAME(DoorFlagEnum)
STUB_COMMAND_NAME(ExitFlagEnum)
STUB_COMMAND_NAME(RoomAlignEnum)
STUB_COMMAND_NAME(RoomLightEnum)
STUB_COMMAND_NAME(RoomLoadFlagEnum)
STUB_COMMAND_NAME(RoomMobFlagEnum)
STUB_COMMAND_NAME(RoomPortableEnum)
STUB_COMMAND_NAME(RoomRidableEnum)
STUB_COMMAND_NAME(RoomSundeathEnum)
#undef STUB_COMMAND_NAME

namespace { // anonymous

class NODISCARD Collector final : public ShortestPathRecipient
{
public:
    std::set<RoomId> hits;

private:
    void virt_receiveShortestPath(QVector<SPNode> spnodes, const int endpoint) final
    {
        hits.insert(spnodes[endpoint].r.getId());
    }
};

struct NODISCARD Fixture final
{
    ProgressCounter pc;
    Map map;

    void apply(Change change) { map = map.applySingleChange(pc, change).map; }

    NODISCARD RoomId add(const int x, const uint32_t serverId)
    {
        const Coordinate pos{x, 0, 0};
        apply(Change{room_change_types::AddPermanentRoom{pos}});
        const RoomId id = map.findRoomHandle(pos).getId();
        apply(Change{room_change_types::SetServerId{id, ServerRoomId{serverId}}});
        return id;
    }

    void connect(const RoomId from, const ExitDirEnum dir, const RoomId to)
    {
        apply(Change{exit_change_types::ModifyExitConnection{ChangeTypeEnum::Add,
                                                             from,
                                                             dir,
                                                             to,
                                                             WaysEnum::TwoWay}});
    }

    void hide(const RoomId room, const ExitDirEnum dir)
    {
        apply(Change{exit_change_types::SetExitFlags{FlagChangeEnum::Set,
                                                     room,
                                                     dir,
                                                     ExitFlags{ExitFlagEnum::DOOR}}});
        apply(Change{exit_change_types::SetDoorFlags{FlagChangeEnum::Set,
                                                     room,
                                                     dir,
                                                     DoorFlags{DoorFlagEnum::HIDDEN}}});
    }

    NODISCARD std::set<RoomId> search(const RoomId origin, const ExplorerRestriction &r) const
    {
        const RoomFilter all{"", Qt::CaseInsensitive, true, PatternKindsEnum::NAME};
        ProgressCounter counter;
        Collector out;
        MapData::shortestPathSearch(counter, map.getRoomHandle(origin), out, all, -1, 0, r);
        return out.hits;
    }
};

NODISCARD ExplorerRestriction makeRestriction(const Map &map,
                                              const RoomId current,
                                              const std::vector<RoomId> &shown,
                                              const DiscoveredExits &found)
{
    auto base = std::make_shared<ExplorerVisibility>();
    for (const RoomId id : shown) {
        base->visible.insert(id);
    }
    return ExplorerRestriction{ExplorerView::makeActive(base, map, current, found),
                               std::make_shared<const DiscoveredExits>(found)};
}

void testSearch()
{
    // a -- b -- c along x. b-c is a secret door. d hangs off a on the west and is hidden.
    // a, b and c are all shown, so only the exit rule can keep the search out of c.
    Fixture f;
    const RoomId a = f.add(0, 10);
    const RoomId b = f.add(1, 11);
    const RoomId c = f.add(2, 12);
    const RoomId d = f.add(-1, 13);
    f.connect(a, ExitDirEnum::EAST, b);
    f.connect(b, ExitDirEnum::EAST, c);
    f.connect(a, ExitDirEnum::WEST, d);
    f.hide(b, ExitDirEnum::EAST);
    f.hide(c, ExitDirEnum::WEST);

    // Not exploring: everything is reachable.
    TEST_ASSERT((f.search(a, {}) == std::set<RoomId>{a, b, c, d}));

    // Exploring: d is hidden, and c is behind an undiscovered secret.
    const auto none = makeRestriction(f.map, a, {a, b, c}, {});
    TEST_ASSERT((f.search(a, none) == std::set<RoomId>{a, b}));

    // Finding the secret from b's side opens the way to c; d stays out.
    const DiscoveredExits found{DiscoveredExit{ServerRoomId{11}, ExitDirEnum::EAST}};
    const auto opened = makeRestriction(f.map, a, {a, b, c}, found);
    TEST_ASSERT((f.search(a, opened) == std::set<RoomId>{a, b, c}));

    // The origin is the player's own room: a hit even when it is not in the shown set.
    const auto lost = makeRestriction(f.map, a, {b}, {});
    TEST_ASSERT(f.search(a, lost).contains(a));
    TEST_ASSERT(!f.search(a, lost).contains(d));
}
} // namespace

int main()
{
    mmqt::HideQDebug forThisTest;
    Map::enableExtraSanityChecks(true);
    testSearch();
    return 0;
}
