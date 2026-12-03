// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors

#include "TestProxy.h"

#include "../src/global/HideQDebug.h"
#include "../src/global/TextUtils.h"
#include "../src/global/progresscounter.h"
#include "../src/map/Change.h"
#include "../src/map/ChangeTypes.h"
#include "../src/map/parseevent.h"
#include "../src/observer/DiscoveredExitsStore.h"
#include "../src/observer/DoorCells.h"
#include "../src/observer/DoorTracker.h"
#include "../src/observer/ExplorerVisibilityService.h"
#include "../src/observer/KnownRooms.h"
#include "../src/observer/KnownRoomsStore.h"
#include "../src/observer/KnownRoomsTracker.h"
#include "../src/proxy/GmcpMessage.h"
#include "../src/proxy/GmcpModule.h"
#include "../src/proxy/GmcpUtils.h"
#include "../src/proxy/telnetfilter.h"

#include <cstdint>
#include <optional>
#include <vector>

#include <QDataStream>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>

void TestProxy::escapeTest()
{
    QCOMPARE(GmcpUtils::escapeGmcpStringData(R"(12345)"), QString(R"(12345)"));
    QCOMPARE(GmcpUtils::escapeGmcpStringData(R"(1.0)"), QString(R"(1.0)"));
    QCOMPARE(GmcpUtils::escapeGmcpStringData(R"(true)"), QString(R"(true)"));
    QCOMPARE(GmcpUtils::escapeGmcpStringData(R"("Hello")"), QString(R"(\"Hello\")"));
    QCOMPARE(GmcpUtils::escapeGmcpStringData("\\\n\r\b\f\t"), QString(R"(\\\n\r\b\f\t)"));
}

void TestProxy::gmcpMessageDeserializeTest()
{
    GmcpMessage gmcp1 = GmcpMessage::fromRawBytes(R"(Core.Hello { "Hello": "world" })");
    QCOMPARE(gmcp1.getName().toQByteArray(), QByteArray("Core.Hello"));
    QCOMPARE(gmcp1.getJson()->toQString(), mmqt::toQStringUtf8(R"({ "Hello": "world" })"));

    GmcpMessage gmcp2 = GmcpMessage::fromRawBytes(R"(Core.Goodbye)");
    QCOMPARE(gmcp2.getName().toQByteArray(), QByteArray("Core.Goodbye"));
    QVERIFY(!gmcp2.getJson());

    GmcpMessage gmcp3 = GmcpMessage::fromRawBytes(R"(External.Discord.Hello)");
    QCOMPARE(gmcp3.getName().toQByteArray(), QByteArray("External.Discord.Hello"));
    QVERIFY(!gmcp3.getJson());
}

void TestProxy::gmcpMessageSerializeTest()
{
    GmcpMessage gmcp1(GmcpMessageTypeEnum::CORE_HELLO);
    QCOMPARE(gmcp1.toRawBytes(), QByteArray("Core.Hello"));

    GmcpMessage gmcp2(GmcpMessageTypeEnum::CORE_HELLO, GmcpJson{"{}"});
    QCOMPARE(gmcp2.toRawBytes(), QByteArray("Core.Hello {}"));
}

void TestProxy::gmcpModuleTest()
{
    GmcpModule module1("Char 1");
    QCOMPARE(mmqt::toQByteArrayUtf8(module1.getNormalizedName()), QByteArray("char"));
    QCOMPARE(module1.getVersion().asUint32(), 1u);
    QVERIFY(module1.isSupported());

    GmcpModule module2("Char.Skills 1");
    QCOMPARE(mmqt::toQByteArrayUtf8(module2.getNormalizedName()), QByteArray("char.skills"));
    QCOMPARE(module2.getVersion().asUint32(), 1u);
    QVERIFY(!module2.isSupported());

    GmcpModule module3("Room");
    QCOMPARE(mmqt::toQByteArrayUtf8(module3.getNormalizedName()), QByteArray("room"));
    QCOMPARE(module3.getVersion().asUint32(), 0u);
    QVERIFY(module3.isSupported());
}

void TestProxy::telnetFilterTest()
{
    test::test_telnetfilter();
}

void TestProxy::knownRoomsHistoryTest()
{
    KnownRooms known;
    QVERIFY(!known.setEnabled(true));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    // Fail closed from the start: nothing is known until the character's history says so.
    QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{99}));
    QVERIFY(!known.getSnapshot().listComplete);
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [1,3,4711]")));
    // Chunks are trusted for additions as they arrive, before the list terminates.
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{4711}));
    QVERIFY(!known.getSnapshot().listComplete);
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.Add 42")));
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{42}));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [19,3]")));
    QVERIFY(!known.getSnapshot().listComplete);
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    const auto snapshot = known.getSnapshot();
    QVERIFY(snapshot.listComplete);
    QCOMPARE(snapshot.rooms.size(), size_t{5});
    QVERIFY(snapshot.isKnown(ServerRoomId{4711}));
    QVERIFY(snapshot.isKnown(ServerRoomId{42}));
    QVERIFY(!snapshot.isKnown(INVALID_SERVER_ROOMID));
    QVERIFY(!snapshot.isKnown(ServerRoomId{99}));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.Add 99")));
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{99}));
    QCOMPARE(known.getSnapshot().generation, snapshot.generation);
    QVERIFY(!snapshot.isKnown(ServerRoomId{99})); // immutable worker snapshot
    const auto revision = known.getSnapshot().revision;
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.Add 99")));
    QCOMPARE(known.getSnapshot().revision, revision);
    known.reset();
    QVERIFY(known.getSnapshot().generation != snapshot.generation);
    QVERIFY(!known.getSnapshot().listComplete);
    QVERIFY(known.getSnapshot().rooms.empty());
}

void TestProxy::knownRoomsSwitchTest()
{
    KnownRooms known;
    QVERIFY(!known.setEnabled(true));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [1,2]")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Frodo"})")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [3,4]")));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    QVERIFY(!known.getSnapshot().listComplete);
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [7]")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    QCOMPARE(known.getSnapshot().rooms.size(), size_t{1});
    QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{1}));
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{7}));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Core.Goodbye")));
    QVERIFY(!known.getSnapshot().listComplete);
    for (const auto *identity : {"Char.Name null", "Char.Name {}", "Char.Name"}) {
        QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [1]")));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes(identity)));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
        QVERIFY(!known.getSnapshot().listComplete);
    }
}

void TestProxy::knownRoomsUnavailableTest()
{
    KnownRooms known;
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    QVERIFY(known.setEnabled(true)); // can be enabled during play
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List false")));
    QVERIFY(!known.getSnapshot().listComplete);
    QVERIFY(known.receive(GmcpMessage::fromRawBytes("Room.Known.Updated")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    QVERIFY(known.getSnapshot().listComplete); // a completed empty list is authoritative
    QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{1}));
    QVERIFY(!known.setEnabled(false));
    QVERIFY(!known.getSnapshot().listComplete);
    QVERIFY(known.setEnabled(true));
    QVERIFY(!known.setEnabled(false));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [1]")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    QVERIFY(!known.getSnapshot().listComplete);
    QVERIFY(known.setEnabled(true));
}

void TestProxy::knownRoomsMalformedTest()
{
    for (const auto *body : {"[1,-2]",
                             "[1,0]",
                             "[1,1.5]",
                             "[1,4294967296]",
                             "[true]",
                             "[null]",
                             "[\"2\"]",
                             "{}",
                             "true",
                             "[broken"}) {
        KnownRooms known;
        QVERIFY(!known.setEnabled(true));
        QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes(QByteArray("Room.Known.List ") + body)));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
        QVERIFY(!known.getSnapshot().listComplete);
    }
    KnownRooms known;
    QVERIFY(!known.setEnabled(true));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [4294967295]")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    for (const auto *body : {"-1", "0", "1.5", "4294967296", "42junk", "[42]"}) {
        const auto revision = known.getSnapshot().revision;
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes(QByteArray("Room.Known.Add ") + body)));
        QCOMPARE(known.getSnapshot().revision, revision);
    }
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{UINT32_MAX}));
    QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{42}));
}

void TestProxy::knownRoomsRefreshTest()
{
    KnownRooms known;
    QVERIFY(!known.setEnabled(true));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [1]")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.Updated")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.Updated")));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    QVERIFY(!known.getSnapshot().listComplete);
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [2]")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{1}));
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{2}));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes("Room.Known.Updated")));
    QVERIFY(!known.getSnapshot().listComplete);
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [3]")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":""})")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    QVERIFY(!known.getSnapshot().listComplete);
}

void TestProxy::knownRoomsTrackerTest()
{
    const auto gmcp = [](const char *text) { return GmcpMessage::fromRawBytes(text); };
    const auto none = []() -> std::optional<KnownRoomsTracker::StoreLocation> {
        return std::nullopt;
    };

    // Disabled by default: it must not ask the server for anything.
    {
        KnownRoomsTracker idle{nullptr, none};
        QStringList sent;
        QObject::connect(&idle, &KnownRoomsTracker::sig_sendGmcp, &idle, [&sent](const auto &msg) {
            sent << QString::fromUtf8(msg.toRawBytes());
        });
        idle.onConnected();
        idle.slot_parseGmcpInput(gmcp(R"(Char.Name {"name":"Bilbo"})"));
        QVERIFY(sent.isEmpty());
        QVERIFY(!idle.isEnabled());
    }

    KnownRoomsTracker tracker{nullptr, none};
    QStringList sent;
    int changes = 0;
    QObject::connect(&tracker, &KnownRoomsTracker::sig_sendGmcp, &tracker, [&sent](const auto &msg) {
        sent << QString::fromUtf8(msg.toRawBytes());
    });
    QObject::connect(&tracker, &KnownRoomsTracker::sig_changed, &tracker, [&changes]() {
        ++changes;
    });
    tracker.setEnabled(true);
    tracker.onConnected();
    tracker.slot_parseGmcpInput(gmcp(R"(Char.Name {"name":"Bilbo"})"));
    // The module is negotiated on demand, immediately followed by one list request.
    QCOMPARE(sent.size(), 2);
    QVERIFY(sent.at(0).startsWith("Core.Supports.Add"));
    QVERIFY(sent.at(0).contains("Room.Known 1"));
    QCOMPARE(sent.at(1), QString("Room.Known.List"));

    const auto beforeList = changes;
    tracker.slot_parseGmcpInput(gmcp("Room.Known.List [1,2]"));
    QCOMPARE(changes, beforeList + 1); // chunks add rooms immediately
    QVERIFY(tracker.getSnapshot().isKnown(ServerRoomId{2}));
    tracker.slot_parseGmcpInput(gmcp("Room.Known.List null"));
    QCOMPARE(changes, beforeList + 2);
    QVERIFY(tracker.getSnapshot().listComplete);
    tracker.onDisconnected();
    QVERIFY(!tracker.getSnapshot().listComplete);
    QVERIFY(tracker.getSnapshot().rooms.empty());
    QCOMPARE(sent.size(), 2); // nothing further is requested while disconnected
}

namespace {
void seedKnownRooms(const QString &directory, const QByteArray &name, const QByteArray &ids)
{
    KnownRooms known;
    known.configureCache(directory, "mume.org:4242", []() {});
    QVERIFY(!known.setEnabled(true));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes("Char.Name {\"name\":\"" + name + "\"}")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List " + ids)));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
}
} // namespace

void TestProxy::knownRoomsPartialListTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    seedKnownRooms(dir.path(), "Bilbo", "[1,2]");

    KnownRooms known;
    known.configureCache(dir.path(), "mume.org:4242", []() {});
    QVERIFY(!known.setEnabled(true));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    // The cached history is usable at once, but it is not an authoritative list.
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{1}));
    QVERIFY(!known.getSnapshot().listComplete);
    // A partial list adds rooms but must not remove anything.
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [2,3]")));
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{3}));
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{1}));
    // A live add during the transfer survives the final replacement.
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.Add 8")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    QVERIFY(known.getSnapshot().listComplete);
    QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{1})); // only a clean end removes IDs
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{2}));
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{3}));
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{8}));
}

void TestProxy::knownRoomsDamagedChunkTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    seedKnownRooms(dir.path(), "Bilbo", "[1,2]");

    KnownRooms known;
    known.configureCache(dir.path(), "mume.org:4242", []() {});
    QVERIFY(!known.setEnabled(true));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [3,4]")));
    // A damaged chunk is ignored entirely, even the valid IDs before the bad one...
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [5,-1]")));
    QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{5}));
    // ...earlier valid chunks stay known...
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{3}));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    // ...and the list can no longer prove that cached rooms are stale.
    QVERIFY(!known.getSnapshot().listComplete);
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{1}));
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{3}));
}

void TestProxy::knownRoomsCacheMissingWarningTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    seedKnownRooms(dir.path(), "Bilbo", "[1,2]");
    const auto path = dir.path();
    KnownRoomsTracker observer{nullptr, [path]() {
                                   return std::optional<KnownRoomsTracker::StoreLocation>{
                                       {path, "mume.org:4242"}};
                               }};
    int warnings = 0;
    QObject::connect(&observer, &KnownRoomsTracker::sig_cacheMissing, &observer, [&warnings]() {
        ++warnings;
    });
    observer.setEnabled(true);
    observer.slot_parseGmcpInput(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})"));
    QVERIFY(observer.getSnapshot().isKnown(ServerRoomId{1})); // restored from the cache
    QCOMPARE(warnings, 0);
    observer.slot_parseGmcpInput(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Frodo"})"));
    QCOMPARE(warnings, 1);
    observer.slot_parseGmcpInput(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Frodo"})"));
    QCOMPARE(warnings, 1);
    // Reads are synchronous, so a character without a cache warns immediately, once.
    observer.onDisconnected();
    observer.slot_parseGmcpInput(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Sam"})"));
    QCOMPARE(warnings, 2);
    observer.slot_parseGmcpInput(GmcpMessage::fromRawBytes("Room.Known.List null"));
    QCOMPARE(warnings, 2);
    observer.onDisconnected();
    observer.setEnabled(false);
    observer.slot_parseGmcpInput(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Merry"})"));
    QCOMPARE(warnings, 2);
    // Enabling mid-session for a character without a cache warns, since Merry is logged in.
    observer.setEnabled(true);
    QCOMPARE(warnings, 3);
    observer.onDisconnected();
    observer.slot_parseGmcpInput(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Pippin"})"));
    QCOMPARE(warnings, 4);
    // Switching to a character that does have a cache never warns.
    observer.slot_parseGmcpInput(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})"));
    QVERIFY(observer.getSnapshot().isKnown(ServerRoomId{1})); // cache hit
    QCOMPARE(warnings, 4);
}

void TestProxy::knownRoomsEnableMidSessionTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    seedKnownRooms(dir.path(), "Bilbo", "[1,2]");

    const auto path = dir.path();
    KnownRoomsTracker tracker{nullptr, [path]() {
                                  return std::optional<KnownRoomsTracker::StoreLocation>{
                                      {path, "mume.org:4242"}};
                              }};
    QStringList sent;
    int warnings = 0;
    QObject::connect(&tracker, &KnownRoomsTracker::sig_sendGmcp, &tracker, [&sent](const auto &msg) {
        sent << QString::fromUtf8(msg.toRawBytes());
    });
    QObject::connect(&tracker, &KnownRoomsTracker::sig_cacheMissing, &tracker, [&warnings]() {
        ++warnings;
    });

    // The player logs in while the feature is off; MUME will not repeat Char.Name.
    tracker.onConnected();
    tracker.slot_parseGmcpInput(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})"));
    QVERIFY(sent.isEmpty());

    tracker.setEnabled(true);
    // The saved history is restored and the server list is requested right away.
    QVERIFY(tracker.getSnapshot().isKnown(ServerRoomId{1}));
    QVERIFY(tracker.getSnapshot().isKnown(ServerRoomId{2}));
    QCOMPARE(warnings, 0);
    QCOMPARE(sent.size(), 2);
    QVERIFY(sent.at(0).startsWith("Core.Supports.Add"));
    QCOMPARE(sent.at(1), QString("Room.Known.List"));

    // A character with no saved history warns once, and is still asked for its list.
    KnownRoomsTracker fresh{nullptr, [path]() {
                                return std::optional<KnownRoomsTracker::StoreLocation>{
                                    {path, "mume.org:4242"}};
                            }};
    QStringList freshSent;
    int freshWarnings = 0;
    QObject::connect(&fresh, &KnownRoomsTracker::sig_sendGmcp, &fresh, [&freshSent](const auto &m) {
        freshSent << QString::fromUtf8(m.toRawBytes());
    });
    QObject::connect(&fresh, &KnownRoomsTracker::sig_cacheMissing, &fresh, [&freshWarnings]() {
        ++freshWarnings;
    });
    fresh.onConnected();
    fresh.slot_parseGmcpInput(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Frodo"})"));
    fresh.setEnabled(true);
    QCOMPARE(freshWarnings, 1);
    QCOMPARE(freshSent.size(), 2);
    QVERIFY(fresh.getSnapshot().rooms.empty());
}

void TestProxy::knownRoomsCacheRestartTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    seedKnownRooms(dir.path(), "Bilbo", "[1,2]");
    int changed = 0;
    {
        KnownRooms known;
        known.configureCache(dir.path(), "mume.org:4242", [&changed]() { ++changed; });
        QVERIFY(!known.setEnabled(true));
        QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
        QVERIFY(!known.getSnapshot().rooms.empty());
        QVERIFY(changed > 0);
        QVERIFY(known.getSnapshot().isKnown(ServerRoomId{1}));
        // Keep the cached view during the slow refresh, then allow truth to remove stale IDs.
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [2,3]")));
        QVERIFY(known.getSnapshot().isKnown(ServerRoomId{1}));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
        QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{1}));
        QVERIFY(known.getSnapshot().isKnown(ServerRoomId{3}));
    }
    KnownRooms next;
    next.configureCache(dir.path(), "mume.org:4242", []() {});
    QVERIFY(!next.setEnabled(true));
    QVERIFY(next.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    QVERIFY(!next.getSnapshot().rooms.empty());
    QVERIFY(!next.getSnapshot().isKnown(ServerRoomId{1}));
    QVERIFY(next.getSnapshot().isKnown(ServerRoomId{3}));
}

void TestProxy::knownRoomsCacheLiveTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    seedKnownRooms(dir.path(), "Bilbo", "[1,2]");
    {
        KnownRooms known;
        known.configureCache(dir.path(), "mume.org:4242", []() {});
        QVERIFY(!known.setEnabled(true));
        QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
        // A discovery arriving before the disk read completes must not be lost.
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.Add 9")));
        QVERIFY(!known.getSnapshot().rooms.empty());
        QVERIFY(known.getSnapshot().isKnown(ServerRoomId{9}));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [1]")));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.Add 10")));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
        QVERIFY(known.getSnapshot().isKnown(ServerRoomId{9}));
        QVERIFY(known.getSnapshot().isKnown(ServerRoomId{10}));
        QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{2}));
        QVERIFY(!known.setEnabled(false));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.Add 11")));
        // Continuous updates are coalesced; ordinary shutdown still saves the last one.
        for (int id = 20; id < 120; ++id) {
            QVERIFY(!known.receive(
                GmcpMessage::fromRawBytes("Room.Known.Add " + QByteArray::number(id))));
        }
    }
    KnownRooms next;
    next.configureCache(dir.path(), "mume.org:4242", []() {});
    QVERIFY(!next.setEnabled(true));
    QVERIFY(next.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    QVERIFY(!next.getSnapshot().rooms.empty());
    QCOMPARE(next.getSnapshot().rooms.size(), size_t{104});
    QVERIFY(next.getSnapshot().isKnown(ServerRoomId{11}));
    QVERIFY(next.getSnapshot().isKnown(ServerRoomId{119}));
}

void TestProxy::knownRoomsCacheInterruptedTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    seedKnownRooms(dir.path(), "Bilbo", "[1,2]");
    {
        KnownRooms known;
        known.configureCache(dir.path(), "mume.org:4242", []() {});
        QVERIFY(!known.setEnabled(true));
        QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
        QVERIFY(!known.getSnapshot().rooms.empty());
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [3]")));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List false")));
        QVERIFY(known.getSnapshot().isKnown(ServerRoomId{1}));
        // Rooms from the interrupted list were still real discoveries.
        QVERIFY(known.getSnapshot().isKnown(ServerRoomId{3}));
        QVERIFY(!known.getSnapshot().listComplete);
    }
    KnownRooms next;
    next.configureCache(dir.path(), "mume.org:4242", []() {});
    QVERIFY(!next.setEnabled(true));
    QVERIFY(next.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    // The good cache was extended, never replaced by the interrupted list.
    QCOMPARE(next.getSnapshot().rooms.size(), size_t{3});
    QVERIFY(next.getSnapshot().isKnown(ServerRoomId{1}));
}

void TestProxy::knownRoomsClientSetTest()
{
    mmqt::HideQDebug forThisTest;
    KnownRoomsTracker tracker{nullptr, []() { return std::nullopt; }};
    std::vector<GmcpMessage> sent;
    QObject::connect(&tracker, &KnownRoomsTracker::sig_sendGmcp, &tracker, [&sent](const auto &m) {
        sent.push_back(m);
    });

    // Disabled: the player's own Core.Supports.Set asks for nothing.
    tracker.onClientSupportsSet();
    QVERIFY(sent.empty());

    // Enabled but before login (clients send their Set at connect): no list to interrupt yet.
    tracker.setEnabled(true);
    sent.clear();
    tracker.onClientSupportsSet();
    QVERIFY(sent.empty());

    // Once a character is known, the set may have dropped Room.Known or interrupted the list.
    tracker.slot_parseGmcpInput(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})"));
    sent.clear();
    tracker.onClientSupportsSet();
    QCOMPARE(sent.size(), size_t{2});
    QVERIFY(sent[0].isCoreSupportsAdd());
    QVERIFY(sent[1].getName().toQString().startsWith("Room.Known.List"));
}

void TestProxy::knownRoomsCacheIdentityTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    seedKnownRooms(dir.path(), "Bilbo", "[1]");
    seedKnownRooms(dir.path(), "Frodo", "[2]");
    KnownRooms known;
    known.configureCache(dir.path(), "mume.org:4242", []() {});
    QVERIFY(!known.setEnabled(true));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Frodo"})")));
    QVERIFY(!known.getSnapshot().rooms.empty());
    QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{1}));
    QVERIFY(known.getSnapshot().isKnown(ServerRoomId{2}));
    QVERIFY(known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [2]")));
    QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
    known.reset();
    QVERIFY(!known.getSnapshot().listComplete);
    KnownRoomsStore other(dir.path(), "another-server:4242");
    QVERIFY(!other.load("Bilbo"));
}

void TestProxy::knownRoomsCacheServerSwitchTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    seedKnownRooms(dir.path(), "Bilbo", "[1,2]");
    {
        KnownRooms known;
        known.configureCache(dir.path(), "mume.org:4242", []() {});
        QVERIFY(!known.setEnabled(true));
        QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
        QVERIFY(!known.getSnapshot().rooms.empty());
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.Add 3")));
        // Replacing a server retains its pending I/O and final updates until teardown.
        known.configureCache(dir.path(), "other.example:4242", []() {});
        QVERIFY(!known.getSnapshot().listComplete);
        QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [99]")));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
        // Immediately returning must read the original server's queued newer snapshot.
        known.configureCache(dir.path(), "mume.org:4242", []() {});
        QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
        QVERIFY(!known.getSnapshot().rooms.empty());
        QVERIFY(known.getSnapshot().isKnown(ServerRoomId{3}));
        QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{99}));
    }
    KnownRooms original;
    original.configureCache(dir.path(), "mume.org:4242", []() {});
    QVERIFY(!original.setEnabled(true));
    QVERIFY(original.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    QVERIFY(!original.getSnapshot().rooms.empty());
    QCOMPARE(original.getSnapshot().rooms.size(), size_t{3});
    QVERIFY(original.getSnapshot().isKnown(ServerRoomId{3}));
    QVERIFY(!original.getSnapshot().isKnown(ServerRoomId{99}));
}

void TestProxy::knownRoomsCacheCaseFoldTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    KnownRoomsStore::Rooms first;
    first.insert(ServerRoomId{1});
    auto latest = first;
    latest.insert(ServerRoomId{2});
    KnownRoomsStore store(dir.path(), "mume.org:4242");
    // Both spellings address the same file and must share the same pending write.
    store.save("Bilbo", first);
    store.save("bilbo", latest);
    const auto loaded = store.load("BILBO");
    QVERIFY(loaded.has_value());
    QVERIFY(*loaded == latest);
}

namespace {
QByteArray storeBytes(const QByteArray &server,
                      const QByteArray &character,
                      const std::vector<uint32_t> &ids,
                      const uint32_t version = 1,
                      const uint32_t declaredCount = UINT32_MAX,
                      const QByteArray &trailing = {})
{
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.setVersion(QDataStream::Qt_6_0);
    out << uint32_t{0x524B4D4D} << version << server << character
        << (declaredCount == UINT32_MAX ? static_cast<uint32_t>(ids.size()) : declaredCount);
    for (const auto id : ids) {
        out << id;
    }
    return bytes + trailing;
}
} // namespace

void TestProxy::knownRoomsCacheCorruptTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    seedKnownRooms(dir.path(), "Bilbo", "[1]");
    const auto files = QDir(dir.path()).entryList({"*.bin"}, QDir::Files);
    QCOMPARE(files.size(), qsizetype{1});

    const QByteArray server = "mume.org:4242";
    // A valid record first, so the harness itself is known to work.
    const auto good = storeBytes(server, "bilbo", {1, 5});
    for (const auto &contents : {QByteArray("garbage"),
                                 QByteArray(),
                                 storeBytes(server, "bilbo", {1}, 2),
                                 storeBytes(server, "frodo", {1}),
                                 storeBytes("other:1", "bilbo", {1}),
                                 storeBytes(server, "bilbo", {0, 1}),       // zero ID
                                 storeBytes(server, "bilbo", {2, 1}),       // unsorted
                                 storeBytes(server, "bilbo", {1, 1}),       // duplicate
                                 storeBytes(server, "bilbo", {1, 2}, 1, 3), // truncated
                                 storeBytes(server, "bilbo", {1, 2}, 1, 1), // padded count
                                 storeBytes(server, "bilbo", {1}, 1, 1, "x"),
                                 storeBytes(server, "bilbo", {}, 1, 4'000'000)}) {
        const auto path = QDir(dir.path()).filePath(files.front());
        for (const auto &candidate : {good, contents}) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(candidate), qint64{candidate.size()});
            file.close();
            KnownRoomsStore store(dir.path(), "mume.org:4242");
            const auto rooms = store.load("Bilbo");
            QCOMPARE(rooms.has_value(), candidate == good);
        }
    }
}

void TestProxy::knownRoomsCacheTruthWinsTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    seedKnownRooms(dir.path(), "Bilbo", "[1,2]");
    {
        KnownRooms known;
        known.configureCache(dir.path(), "mume.org:4242", []() {});
        QVERIFY(!known.setEnabled(true));
        QVERIFY(known.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
        // The cached view is available at once, and server truth then replaces it.
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List [3]")));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.List null")));
        QTest::qWait(100);
        QVERIFY(!known.getSnapshot().isKnown(ServerRoomId{1}));
        QVERIFY(known.getSnapshot().isKnown(ServerRoomId{3}));
        // Check a normal debounced save before shutdown, not only destructor flushing.
        const auto containsId = [&dir](const uint32_t id) {
            KnownRoomsStore reader(dir.path(), "mume.org:4242");
            const auto rooms = reader.load("Bilbo");
            return rooms && rooms->contains(ServerRoomId{id});
        };
        QTRY_VERIFY(containsId(3));
        QVERIFY(!known.receive(GmcpMessage::fromRawBytes("Room.Known.Add 4")));
        QTRY_VERIFY(containsId(4));
    }
    KnownRooms next;
    next.configureCache(dir.path(), "mume.org:4242", []() {});
    QVERIFY(!next.setEnabled(true));
    QVERIFY(next.receive(GmcpMessage::fromRawBytes(R"(Char.Name {"name":"Bilbo"})")));
    QVERIFY(!next.getSnapshot().rooms.empty());
    QCOMPARE(next.getSnapshot().rooms.size(), size_t{2});
    QVERIFY(next.getSnapshot().isKnown(ServerRoomId{4}));
}

namespace {
QByteArray exitsBytes(const QByteArray &server,
                      const QByteArray &character,
                      const std::vector<std::pair<uint32_t, uint8_t>> &entries,
                      const uint32_t version = 1,
                      const uint32_t declaredCount = UINT32_MAX,
                      const QByteArray &trailing = {})
{
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.setVersion(QDataStream::Qt_6_0);
    out << uint32_t{0x58444D4D} << version << server << character
        << (declaredCount == UINT32_MAX ? static_cast<uint32_t>(entries.size()) : declaredCount);
    for (const auto &[room, dir] : entries) {
        out << room << dir;
    }
    return bytes + trailing;
}

DiscoveredExits exitSet(const std::vector<std::pair<uint32_t, ExitDirEnum>> &entries)
{
    DiscoveredExits exits;
    for (const auto &[room, dir] : entries) {
        exits.insert(DiscoveredExit{ServerRoomId{room}, dir});
    }
    return exits;
}
} // namespace

void TestProxy::discoveredExitsStoreTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto saved = exitSet(
        {{7, ExitDirEnum::EAST}, {3, ExitDirEnum::UP}, {3, ExitDirEnum::NORTH}});
    {
        DiscoveredExitsStore store(dir.path(), "mume.org:4242");
        QVERIFY(!store.load("Bilbo").has_value()); // nothing yet
        store.save("Bilbo", saved);
        // A pending write is never older than what a read returns.
        const auto loaded = store.load("BILBO");
        QVERIFY(loaded.has_value());
        QVERIFY(*loaded == saved);
        store.save("Bilbo", saved); // flushed on destruction
    }
    DiscoveredExitsStore again(dir.path(), "mume.org:4242");
    const auto loaded = again.load("bilbo");
    QVERIFY(loaded.has_value());
    QVERIFY(*loaded == saved);
    // Another character or another server never sees them.
    QVERIFY(!again.load("Frodo").has_value());
    DiscoveredExitsStore other(dir.path(), "other.example:4242");
    QVERIFY(!other.load("Bilbo").has_value());
    // An empty set is a valid, distinct record.
    again.save("Frodo", {}, true);
    const auto empty = again.load("Frodo");
    QVERIFY(empty.has_value() && empty->empty());
}

void TestProxy::discoveredExitsDamagedTest()
{
    const QByteArray server = "mume.org:4242";
    const auto east = static_cast<uint8_t>(ExitDirEnum::EAST);
    const auto good = exitsBytes(server, "bilbo", {{1, east}, {5, east}});
    const auto bad = {QByteArray("garbage"),
                      QByteArray(),
                      exitsBytes(server, "bilbo", {{1, east}}, 2),
                      exitsBytes(server, "frodo", {{1, east}}),
                      exitsBytes("other:1", "bilbo", {{1, east}}),
                      exitsBytes(server, "bilbo", {{0, east}}), // zero room
                      exitsBytes(server, "bilbo", {{1, 9}}),    // bad direction
                      exitsBytes(server, "bilbo", {{1, static_cast<uint8_t>(ExitDirEnum::UNKNOWN)}}),
                      exitsBytes(server, "bilbo", {{5, east}, {1, east}}),       // unsorted
                      exitsBytes(server, "bilbo", {{1, east}, {1, east}}),       // duplicate
                      exitsBytes(server, "bilbo", {{1, east}, {2, east}}, 1, 3), // truncated
                      exitsBytes(server, "bilbo", {{1, east}, {2, east}}, 1, 1), // padded count
                      exitsBytes(server, "bilbo", {{1, east}}, 1, 1, "x"),
                      exitsBytes(server, "bilbo", {}, 1, 4'000'000)};
    for (const auto &contents : bad) {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            DiscoveredExitsStore seed(dir.path(), server);
            seed.save("Bilbo", exitSet({{1, ExitDirEnum::EAST}}), true);
        }
        const auto files = QDir(dir.path()).entryList({"*.exits"}, QDir::Files);
        QCOMPARE(files.size(), qsizetype{1});
        const auto path = QDir(dir.path()).filePath(files.front());

        // The harness itself works: a valid record loads.
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(good), qint64{good.size()});
            file.close();
            DiscoveredExitsStore ok(dir.path(), server);
            const auto loaded = ok.load("Bilbo");
            QVERIFY(loaded.has_value());
            QCOMPARE(loaded->size(), size_t{2});
        }

        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(contents), qint64{contents.size()});
        file.close();

        DiscoveredExitsStore store(dir.path(), server);
        QVERIFY(!store.load("Bilbo").has_value());
        // The damaged file is kept for recovery instead of being replaced by a later save.
        QVERIFY(QFile::exists(path + ".corrupt"));
        QFile kept(path + ".corrupt");
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), contents);
        store.save("Bilbo", exitSet({{9, ExitDirEnum::WEST}}), true);
        const auto fresh = store.load("Bilbo");
        QVERIFY(fresh.has_value());
        QCOMPARE(fresh->size(), size_t{1});
        QVERIFY(QFile::exists(path + ".corrupt"));
    }
}

void TestProxy::discoveredExitsRepeatedDamageTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QByteArray server = "mume.org:4242";
    const auto corrupt = [&dir, &server](const QByteArray &contents) {
        {
            DiscoveredExitsStore store(dir.path(), server);
            store.save("Bilbo", exitSet({{1, ExitDirEnum::EAST}}), true);
        }
        const auto files = QDir(dir.path()).entryList({"*.exits"}, QDir::Files);
        QCOMPARE(files.size(), qsizetype{1});
        QFile file(QDir(dir.path()).filePath(files.front()));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(contents), qint64{contents.size()});
        file.close();
        DiscoveredExitsStore store(dir.path(), server);
        QVERIFY(!store.load("Bilbo").has_value());
    };
    // Returns the file's contents, or a marker if there is not exactly one such file.
    const auto read = [&dir](const QString &suffix) -> QByteArray {
        const auto files = QDir(dir.path()).entryList({"*.exits" + suffix}, QDir::Files);
        if (files.size() != 1) {
            return "<expected exactly one file>";
        }
        QFile file(QDir(dir.path()).filePath(files.front()));
        if (!file.open(QIODevice::ReadOnly)) {
            return "<cannot open>";
        }
        return file.readAll();
    };

    corrupt("first damage");
    QCOMPARE(read(".corrupt"), QByteArray("first damage"));
    // A second corruption keeps the first copy and sets its own aside.
    corrupt("second damage");
    QCOMPARE(read(".corrupt"), QByteArray("first damage"));
    QCOMPARE(read(".corrupt.1"), QByteArray("second damage"));
    corrupt("third damage");
    QCOMPARE(read(".corrupt"), QByteArray("first damage"));
    QCOMPARE(read(".corrupt.1"), QByteArray("second damage"));
    QCOMPARE(read(".corrupt.2"), QByteArray("third damage"));
}

void TestProxy::discoveredExitsTrackerTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.path();
    const auto locator = [path]() {
        return std::optional<KnownRoomsTracker::StoreLocation>{{path, "mume.org:4242"}};
    };
    const auto gmcp = [](const QByteArray &text) { return GmcpMessage::fromRawBytes(text); };
    const auto roomInfo = [](const int id, const QByteArray &exits) {
        return GmcpMessage::fromRawBytes("Room.Info {\"id\":" + QByteArray::number(id)
                                         + ",\"exits\":" + exits + "}");
    };

    {
        KnownRoomsTracker tracker{nullptr, locator};
        int changes = 0;
        QObject::connect(&tracker, &KnownRoomsTracker::sig_exitsChanged, &tracker, [&changes]() {
            ++changes;
        });
        tracker.setEnabled(true);
        tracker.onConnected();
        tracker.slot_parseGmcpInput(gmcp(R"(Char.Name {"name":"Bilbo"})"));
        QVERIFY(tracker.getDiscoveredExits().empty());

        // Only exits the server flags "hidden" count; closed, plain, and unflagged ones do not.
        const auto before = changes;
        tracker.slot_parseGmcpInput(roomInfo(42,
                                             R"({"n":{"id":43,"flags":["hidden"]},)"
                                             R"("e":{"id":44,"flags":["closed"]},)"
                                             R"("s":{"id":45},"w":{"id":46,"flags":[]}})"));
        QVERIFY(tracker.getDiscoveredExits() == exitSet({{42, ExitDirEnum::NORTH}}));
        QCOMPARE(changes, before + 1);

        // Reseeing the same exit is not a change.
        tracker.slot_parseGmcpInput(roomInfo(42, R"({"n":{"id":43,"flags":["hidden","closed"]}})"));
        QCOMPARE(changes, before + 1);

        // Malformed or unidentified Room.Info records nothing.
        tracker.slot_parseGmcpInput(roomInfo(0, R"({"u":{"flags":["hidden"]}})"));
        tracker.slot_parseGmcpInput(roomInfo(-5, R"({"u":{"flags":["hidden"]}})"));
        tracker.slot_parseGmcpInput(gmcp(R"(Room.Info {"exits":{"u":{"flags":["hidden"]}}})"));
        tracker.slot_parseGmcpInput(gmcp(R"(Room.Info {"id":50,"exits":[]})"));
        tracker.slot_parseGmcpInput(gmcp("Room.Info [broken"));
        QVERIFY(tracker.getDiscoveredExits() == exitSet({{42, ExitDirEnum::NORTH}}));

        // The server later omits the hidden exit (the door re-hid): never deletes the find.
        tracker.slot_parseGmcpInput(roomInfo(42, R"({"e":{"id":44}})"));
        QVERIFY(tracker.getDiscoveredExits() == exitSet({{42, ExitDirEnum::NORTH}}));

        // A completed room list replaces rooms only, never exits.
        tracker.slot_parseGmcpInput(gmcp("Room.Known.List [1,2,3]"));
        tracker.slot_parseGmcpInput(gmcp("Room.Known.List null"));
        QVERIFY(tracker.getSnapshot().listComplete);
        tracker.slot_parseGmcpInput(gmcp("Room.Known.Updated"));
        QVERIFY(tracker.getDiscoveredExits() == exitSet({{42, ExitDirEnum::NORTH}}));

        // Another character starts clean, and gets their own finds.
        tracker.slot_parseGmcpInput(gmcp(R"(Char.Name {"name":"Frodo"})"));
        QVERIFY(tracker.getDiscoveredExits().empty());
        tracker.slot_parseGmcpInput(roomInfo(60, R"({"s":{"id":61,"flags":["hidden"]}})"));
        QVERIFY(tracker.getDiscoveredExits() == exitSet({{60, ExitDirEnum::SOUTH}}));

        // Switching back restores the first character's finds, without Frodo's.
        tracker.slot_parseGmcpInput(gmcp(R"(Char.Name {"name":"Bilbo"})"));
        QVERIFY(tracker.getDiscoveredExits() == exitSet({{42, ExitDirEnum::NORTH}}));

        // Logging out forgets the in-memory set but not the saved one.
        tracker.onDisconnected();
        QVERIFY(tracker.getDiscoveredExits().empty());
    }

    // The finds survive a restart.
    KnownRoomsTracker next{nullptr, locator};
    next.setEnabled(true);
    next.onConnected();
    next.slot_parseGmcpInput(gmcp(R"(Char.Name {"name":"Bilbo"})"));
    QVERIFY(next.getDiscoveredExits() == exitSet({{42, ExitDirEnum::NORTH}}));
    next.slot_parseGmcpInput(gmcp(R"(Char.Name {"name":"Frodo"})"));
    QVERIFY(next.getDiscoveredExits() == exitSet({{60, ExitDirEnum::SOUTH}}));

    // Disabling it after use stops recording too, and keeps what was already found.
    next.setEnabled(false);
    next.slot_parseGmcpInput(roomInfo(70, R"({"n":{"id":71,"flags":["hidden"]}})"));
    QVERIFY(next.getDiscoveredExits() == exitSet({{60, ExitDirEnum::SOUTH}}));

    // While the tracker has never been enabled it records and writes nothing.
    QTemporaryDir quietDir;
    QVERIFY(quietDir.isValid());
    const auto quietPath = quietDir.path();
    KnownRoomsTracker quiet{nullptr, [quietPath]() {
                                return std::optional<KnownRoomsTracker::StoreLocation>{
                                    {quietPath, "mume.org:4242"}};
                            }};
    quiet.onConnected();
    quiet.slot_parseGmcpInput(gmcp(R"(Char.Name {"name":"Bilbo"})"));
    quiet.slot_parseGmcpInput(roomInfo(42, R"({"n":{"id":43,"flags":["hidden"]}})"));
    QVERIFY(quiet.getDiscoveredExits().empty());
    QVERIFY(QDir(quietPath).isEmpty());
}

void TestProxy::discoveredExitsUpdateTest()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.path();
    const auto locator = [path]() {
        return std::optional<KnownRoomsTracker::StoreLocation>{{path, "mume.org:4242"}};
    };
    const auto gmcp = [](const QByteArray &text) { return GmcpMessage::fromRawBytes(text); };
    KnownRoomsTracker tracker{nullptr, locator};
    int changes = 0;
    QObject::connect(&tracker, &KnownRoomsTracker::sig_exitsChanged, &tracker, [&changes]() {
        ++changes;
    });
    tracker.setEnabled(true);
    tracker.onConnected();
    tracker.slot_parseGmcpInput(gmcp(R"(Char.Name {"name":"Bilbo"})"));

    // Without a Room.Info there is no room for it to be about.
    tracker.slot_parseGmcpInput(gmcp(R"(Room.UpdateExits {"n":{"flags":["hidden"],"name":"x"}})"));
    QVERIFY(tracker.getDiscoveredExits().empty());

    // A secret found while standing in the room arrives as Room.UpdateExits, not a new Room.Info.
    tracker.slot_parseGmcpInput(gmcp(R"(Room.Info {"id":42,"exits":{"e":{"id":44}}})"));
    QVERIFY(tracker.getDiscoveredExits().empty());
    const auto before = changes;
    tracker.slot_parseGmcpInput(gmcp(R"(Room.UpdateExits {"n":{"flags":["hidden"],"name":"x"}})"));
    QVERIFY(tracker.getDiscoveredExits() == exitSet({{42, ExitDirEnum::NORTH}}));
    QCOMPARE(changes, before + 1);

    // A closed door, a removed exit and a repeat find nothing new.
    tracker.slot_parseGmcpInput(gmcp(R"(Room.UpdateExits {"e":{"flags":["closed"],"name":"g"}})"));
    tracker.slot_parseGmcpInput(gmcp(R"(Room.UpdateExits {"s":false})"));
    tracker.slot_parseGmcpInput(gmcp(R"(Room.UpdateExits {"n":{"flags":["hidden"],"name":"x"}})"));
    QVERIFY(tracker.getDiscoveredExits() == exitSet({{42, ExitDirEnum::NORTH}}));
    QCOMPARE(changes, before + 1);

    // A reconnect forgets the room: an update then is about nothing we know.
    tracker.onDisconnected();
    tracker.onConnected();
    tracker.slot_parseGmcpInput(gmcp(R"(Char.Name {"name":"Bilbo"})"));
    tracker.slot_parseGmcpInput(gmcp(R"(Room.UpdateExits {"w":{"flags":["hidden"],"name":"x"}})"));
    QVERIFY(tracker.getDiscoveredExits() == exitSet({{42, ExitDirEnum::NORTH}}));
}

namespace {
// A tiny map along x, built the way the map tests build theirs.
struct NODISCARD ServiceMap final
{
    ProgressCounter pc;
    Map map;

    void apply(Change change) { map = map.applySingleChange(pc, change).map; }

    NODISCARD RoomId add(const int x, const std::optional<uint32_t> serverId = std::nullopt)
    {
        const Coordinate pos{x, 0, 0};
        apply(Change{room_change_types::AddPermanentRoom{pos}});
        const RoomId id = map.findRoomHandle(pos).getId();
        if (serverId) {
            apply(Change{room_change_types::SetServerId{id, ServerRoomId{*serverId}}});
        }
        return id;
    }
    NODISCARD RoomId addTemporary(const int x)
    {
        const Coordinate pos{x, 0, 0};
        apply(Change{room_change_types::AddRoom2{pos, *ParseEvent::createDummyEvent()}});
        return map.findRoomHandle(pos).getId();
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
};

ImmUnorderedSet<ServerRoomId> serverIds(const std::vector<uint32_t> &ids)
{
    ImmUnorderedSet<ServerRoomId> rooms;
    for (const auto id : ids) {
        rooms.insert(ServerRoomId{id});
    }
    return rooms;
}
} // namespace

void TestProxy::explorerServiceInactiveTest()
{
    mmqt::HideQDebug forThisTest;
    ServiceMap m;
    const RoomId a = m.add(0, 10);
    const RoomId b = m.add(1, 11);
    m.connect(a, ExitDirEnum::EAST, b);

    ExplorerVisibilityService service{nullptr};
    service.setMap(m.map);
    service.setKnown(serverIds({10}), 1, 1);
    service.setCurrentRoom(a);
    QTest::qWait(150);
    // Inactive: nothing is computed and everything is shown.
    QCOMPARE(service.getComputeCount(), uint64_t{0});
    QVERIFY(!service.getView().isActive());
    QVERIFY(service.getView().shows(a));
    QVERIFY(service.getView().shows(b));
    QVERIFY(service.getPlacedRooms().empty());

    // Switching it off again goes back to showing everything and stops further work.
    service.setActive(true);
    QTRY_VERIFY(service.getComputeCount() >= 1);
    service.setActive(false);
    QVERIFY(!service.getView().isActive());
    QVERIFY(service.getView().shows(b));
    const auto count = service.getComputeCount();
    service.setKnown(serverIds({10, 11}), 2, 1);
    QTest::qWait(150);
    QCOMPARE(service.getComputeCount(), count);
}

void TestProxy::explorerServiceViewTest()
{
    mmqt::HideQDebug forThisTest;
    ServiceMap m;
    const RoomId a = m.add(0, 10);
    const RoomId b = m.add(1, 11);
    const RoomId c = m.add(2, 12);
    m.connect(a, ExitDirEnum::EAST, b);
    m.connect(b, ExitDirEnum::EAST, c);

    ExplorerVisibilityService service{nullptr};
    service.setMap(m.map);
    service.setKnown(serverIds({10}), 1, 1);
    service.setActive(true);
    // Before the first computation finishes the view is active and fails closed.
    QVERIFY(service.getView().isActive());
    QVERIFY(service.getView().isHidden(a));

    QTRY_VERIFY(service.getView().shows(a));
    QVERIFY(service.getView().isHidden(b));
    QVERIFY(service.getView().isHidden(c));

    // The player's room is an immediate overlay and needs no recomputation.
    const auto count = service.getComputeCount();
    service.setCurrentRoom(c);
    QVERIFY(service.getView().shows(c));
    QVERIFY(service.getView().isHidden(b));
    QTest::qWait(150);
    QCOMPARE(service.getComputeCount(), count);

    // A discovery shows up once the coalesced computation finishes.
    service.setKnown(serverIds({10, 11}), 2, 1);
    QTRY_VERIFY(service.getView().shows(b));
    QCOMPARE(service.getComputeCount(), count + 1);
}

void TestProxy::explorerServiceFoundMaskTest()
{
    mmqt::HideQDebug forThisTest;
    ServiceMap m;
    const RoomId a = m.add(0, 10);
    const RoomId b = m.add(1, 11);
    m.connect(a, ExitDirEnum::EAST, b);
    m.hide(a, ExitDirEnum::EAST);
    m.hide(b, ExitDirEnum::WEST);
    const Coordinate ca{0, 0, 0};
    const Coordinate cb{1, 0, 0};

    ExplorerVisibilityService service{nullptr};
    service.setMap(m.map);
    service.setDiscoveredExits({}, 1);
    // Nothing is found before the first computation, and the renderer is told so by a null mask.
    QVERIFY(service.getFoundMask() == nullptr);
    service.setActive(true);
    QVERIFY(service.getFoundMask() == nullptr);

    QTRY_VERIFY(service.getFoundMask() != nullptr);
    const auto none = service.getFoundMask();
    QVERIFY(!none->empty());
    QVERIFY(!none->isFound(ca, ExitDirEnum::EAST));
    QVERIFY(!none->isFound(cb, ExitDirEnum::WEST));
    // The fog and the found-secret mask describe the same cells.
    QCOMPARE(none->width, service.getFogMask()->width);
    QCOMPARE(none->height, service.getFogMask()->height);
    QCOMPARE(none->depth, service.getFogMask()->depth);

    // A find sets both sides of the door once the coalesced computation finishes.
    service.setDiscoveredExits(exitSet({{10, ExitDirEnum::EAST}}), 2);
    QTRY_VERIFY(service.getFoundMask() != none);
    QVERIFY(service.getFoundMask()->isFound(ca, ExitDirEnum::EAST));
    QVERIFY(service.getFoundMask()->isFound(cb, ExitDirEnum::WEST));

    // Another character: nothing found, and no stale mask is left to show.
    service.onCharacterChanged();
    QVERIFY(service.getFoundMask() == nullptr);
}

void TestProxy::explorerServiceCacheKeyTest()
{
    mmqt::HideQDebug forThisTest;
    ServiceMap m;
    const RoomId a = m.add(0, 10);
    const RoomId b = m.add(1, 11);
    m.connect(a, ExitDirEnum::EAST, b);

    ExplorerVisibilityService service{nullptr};
    service.setMap(m.map);
    service.setKnown(serverIds({10}), 1, 1);
    service.setDiscoveredExits({}, 1);
    service.setActive(true);
    QTRY_VERIFY(service.getView().shows(a));
    QTest::qWait(100);
    const auto count = service.getComputeCount();
    QCOMPARE(count, uint64_t{1});

    // The same key never recomputes: same map pointer, same revisions, same generation.
    service.setMap(m.map);
    service.setKnown(serverIds({10, 11}), 1, 1); // revision unchanged, so contents are ignored
    service.setDiscoveredExits({}, 1);
    service.setActive(true);
    QTest::qWait(150);
    QCOMPARE(service.getComputeCount(), count);
    QVERIFY(!service.getView().shows(b));

    // A different map pointer, revision, generation, or exits revision each recompute.
    m.apply(Change{room_change_types::AddPermanentRoom{Coordinate{5, 0, 0}}});
    service.setMap(m.map);
    QTRY_COMPARE(service.getComputeCount(), count + 1);
    service.setKnown(serverIds({10, 11}), 2, 1);
    QTRY_COMPARE(service.getComputeCount(), count + 2);
    service.setKnown(serverIds({10, 11}), 2, 2);
    QTRY_COMPARE(service.getComputeCount(), count + 3);
    service.setDiscoveredExits(exitSet({{10, ExitDirEnum::EAST}}), 2);
    QTRY_COMPARE(service.getComputeCount(), count + 4);
}

void TestProxy::explorerServiceCoalescingTest()
{
    mmqt::HideQDebug forThisTest;
    ServiceMap m;
    const RoomId a = m.add(0, 10);
    const RoomId b = m.add(1, 11);
    m.connect(a, ExitDirEnum::EAST, b);

    ExplorerVisibilityService service{nullptr};
    service.setMap(m.map);
    service.setActive(true);
    for (uint64_t revision = 1; revision <= 25; ++revision) {
        service.setKnown(serverIds({10, 11}), revision, 1);
    }
    QTRY_VERIFY(service.getView().shows(b));
    QTest::qWait(150);
    // A burst of changes is coalesced into very few computations, and the last one wins.
    QVERIFY(service.getComputeCount() <= 3);
    QVERIFY(service.getView().shows(a));
}

void TestProxy::explorerServicePlacedRoomsTest()
{
    mmqt::HideQDebug forThisTest;
    ServiceMap m;
    const RoomId known = m.add(0, 10);
    const RoomId noId = m.add(1);
    const RoomId temp = m.addTemporary(2);
    const RoomId otherNoId = m.add(3);
    m.connect(known, ExitDirEnum::EAST, noId);

    const auto make = [&m](ExplorerVisibilityService &service) {
        service.setMap(m.map);
        service.setKnown(serverIds({10}), 1, 1);
        service.setActive(true);
    };

    {
        ExplorerVisibilityService service{nullptr};
        make(service);
        // Only a permanent room without a server ID is placed.
        service.setCurrentRoom(known);
        service.setCurrentRoom(temp);
        QVERIFY(service.getPlacedRooms().empty());
        service.setCurrentRoom(noId);
        QVERIFY(service.getPlacedRooms().contains(noId));
        QCOMPARE(service.getPlacedRooms().size(), size_t{1});
        // Once the player moves on, the room stays shown for the session.
        service.setCurrentRoom(known);
        QTRY_VERIFY(service.getView().shows(noId));
        QVERIFY(!service.getView().shows(otherNoId));
        QVERIFY(!service.getView().shows(temp));
        // Re-entering does not count again.
        const auto count = service.getComputeCount();
        service.setCurrentRoom(noId);
        service.setCurrentRoom(known);
        QTest::qWait(150);
        QCOMPARE(service.getComputeCount(), count);
    }

    // Each of the three triggers forgets placed rooms and fails closed at once.
    using Trigger = std::function<void(ExplorerVisibilityService &)>;
    const std::vector<std::pair<const char *, Trigger>> triggers{
        {"disconnect", [](ExplorerVisibilityService &s) { s.onDisconnected(); }},
        {"character change", [](ExplorerVisibilityService &s) { s.onCharacterChanged(); }},
        {"map load", [](ExplorerVisibilityService &s) { s.onMapLoaded(); }},
    };
    for (const auto &[name, trigger] : triggers) {
        ExplorerVisibilityService service{nullptr};
        make(service);
        service.setCurrentRoom(noId);
        service.setCurrentRoom(known);
        QTRY_VERIFY2(service.getView().shows(noId), name);
        trigger(service);
        QVERIFY2(service.getPlacedRooms().empty(), name);
        // Fails closed immediately: even the known room is hidden until recomputed.
        QVERIFY2(service.getView().isHidden(known) || service.getView().shows(known), name);
        QVERIFY2(!service.getView().shows(noId), name);
        QTRY_VERIFY2(service.getView().shows(known), name);
        QVERIFY2(!service.getView().shows(noId), name);
    }
}

void TestProxy::explorerServiceStaleResultTest()
{
    mmqt::HideQDebug forThisTest;
    ServiceMap m;
    const RoomId a = m.add(0, 10);
    const RoomId b = m.add(1, 11);
    m.connect(a, ExitDirEnum::EAST, b);

    ExplorerVisibilityService service{nullptr};
    service.setMap(m.map);
    service.setKnown(serverIds({10}), 1, 1);
    service.setActive(true);
    // Stop as soon as the first computation has started, before its result is applied.
    QTRY_VERIFY(service.getComputeCount() >= 1);
    service.setKnown({}, 2, 2);
    service.onCharacterChanged(); // the previous character's result must never be shown
    QVERIFY(!service.getView().shows(a));
    // Watch every published view, not just the final one: a stale result that is shown briefly
    // and then corrected by a later computation would still be a leak.
    bool leaked = false;
    QObject::connect(&service, &ExplorerVisibilityService::sig_changed, &service, [&]() {
        leaked = leaked || service.getView().shows(a);
    });
    QTest::qWait(300);
    QVERIFY(!leaked);
    QVERIFY(!service.getView().shows(a));
    QVERIFY(service.getView().isHidden(a));
}

void TestProxy::explorerServicePublicBaseTest()
{
    mmqt::HideQDebug forThisTest;
    ServiceMap m;
    const RoomId a = m.add(0, 10);
    const RoomId b = m.add(1, 11);
    m.connect(a, ExitDirEnum::EAST, b);

    // A base computed from nothing belongs to nobody: changing character keeps it on screen,
    // so the map does not go blank while the new character's data is computed.
    {
        ExplorerVisibilityService service{nullptr};
        service.setMap(m.map);
        service.setActive(true);
        QTRY_VERIFY(service.getBase() != nullptr);
        const auto publicBase = service.getBase();
        const auto publicMask = service.getFogMask();
        service.onCharacterChanged();
        QVERIFY(service.getBase() == publicBase);
        QVERIFY(service.getFogMask() == publicMask);
    }
    // A base computed from a character's known rooms is theirs: it is dropped at once.
    {
        ExplorerVisibilityService service{nullptr};
        service.setMap(m.map);
        service.setKnown(serverIds({10}), 1, 1);
        service.setActive(true);
        QTRY_VERIFY(service.getBase() != nullptr);
        service.onCharacterChanged();
        QVERIFY(service.getBase() == nullptr);
        QVERIFY(service.getFogMask() == nullptr);
    }
    // The same goes for finds.
    {
        ExplorerVisibilityService service{nullptr};
        service.setMap(m.map);
        service.setDiscoveredExits(exitSet({{10, ExitDirEnum::EAST}}), 1);
        service.setActive(true);
        QTRY_VERIFY(service.getBase() != nullptr);
        service.onDisconnected();
        QVERIFY(service.getBase() == nullptr);
    }
}

namespace {
GmcpMessage roomInfo(const int id, const char *const exits)
{
    return GmcpMessage::fromRawBytes(
        QString("Room.Info {\"id\":%1,\"exits\":%2}").arg(id).arg(exits).toUtf8());
}
} // namespace

void TestProxy::doorTrackerTest()
{
    auto now = DoorTracker::Clock::time_point{};
    DoorTracker tracker{[&now]() { return now; }};
    const ServerRoomId r{5};
    const auto east = ExitDirEnum::EAST;

    // First sight of a door snaps, whatever its state. A plain exit is not a door.
    auto changes = tracker.receive(
        roomInfo(5, R"({"e":{"id":6,"name":"gate","flags":["closed"]},"n":{"id":7}})"));
    QCOMPARE(changes.size(), size_t{1});
    QVERIFY(changes[0] == (DoorChange{r, east, DoorObservationEnum::CLOSED, false}));
    QCOMPARE(tracker.get(r, east).value(), DoorObservationEnum::CLOSED);
    QVERIFY(!tracker.get(r, ExitDirEnum::NORTH).has_value());

    // The same state again is still reported (the other half of the door may have been seen
    // since), but never animates.
    changes = tracker.receive(roomInfo(5, R"({"e":{"id":6,"name":"gate","flags":["closed"]}})"));
    QCOMPARE(changes.size(), size_t{1});
    QVERIFY(changes[0] == (DoorChange{r, east, DoorObservationEnum::CLOSED, false}));

    // A live change in the room we are standing in animates; no flag at all means open.
    now += std::chrono::minutes(1);
    changes = tracker.receive(roomInfo(5, R"({"e":{"id":6,"name":"gate"}})"));
    QCOMPARE(changes.size(), size_t{1});
    QVERIFY(changes[0] == (DoorChange{r, east, DoorObservationEnum::OPEN, true}));
    changes = tracker.receive(roomInfo(5, R"({"e":{"id":6,"name":"gate","flags":["broken"]}})"));
    QVERIFY(changes[0] == (DoorChange{r, east, DoorObservationEnum::BROKEN, true}));

    // Leaving and coming back: what changed meanwhile is learned on entry, so it snaps.
    QVERIFY(tracker.receive(roomInfo(9, R"({"w":{"id":5,"name":"gate","flags":["closed"]}})")).size()
            == 1);
    changes = tracker.receive(roomInfo(5, R"({"e":{"id":6,"name":"gate","flags":["closed"]}})"));
    QCOMPARE(changes.size(), size_t{1});
    QVERIFY(changes[0] == (DoorChange{r, east, DoorObservationEnum::CLOSED, false}));

    // Not a Room.Info, or malformed: ignored.
    QVERIFY(tracker.receive(GmcpMessage::fromRawBytes("Room.Known.Add 42")).empty());
    QVERIFY(tracker.receive(GmcpMessage::fromRawBytes(R"(Room.Info {"id":0,"exits":{}})")).empty());
    QVERIFY(tracker.receive(GmcpMessage::fromRawBytes("Room.Info null")).empty());
}

void TestProxy::doorCellsTest()
{
    mmqt::HideQDebug forThisTest;
    ServiceMap m;
    const auto door = [&m](const RoomId room, const ExitDirEnum dir) {
        m.apply(Change{exit_change_types::SetExitFlags{FlagChangeEnum::Set,
                                                       room,
                                                       dir,
                                                       ExitFlags{ExitFlagEnum::DOOR}}});
    };
    const auto both = [&](const RoomId from, const ExitDirEnum dir, const RoomId to) {
        m.connect(from, dir, to);
        door(from, dir);
        door(to, opposite(dir));
    };
    const RoomId a = m.add(0, 10);
    const RoomId b = m.add(1, 11);
    both(a, ExitDirEnum::EAST, b); // a two-way door

    // One-way: c has a door east into d, but d has no way back.
    const RoomId c = m.add(2, 12);
    const RoomId d = m.add(3, 13);
    m.apply(Change{exit_change_types::ModifyExitConnection{ChangeTypeEnum::Add,
                                                           c,
                                                           ExitDirEnum::EAST,
                                                           d,
                                                           WaysEnum::OneWay}});
    door(c, ExitDirEnum::EAST);

    // The reverse exit is a plain exit, not a door.
    const RoomId e = m.add(4, 14);
    const RoomId f = m.add(5, 15);
    m.connect(e, ExitDirEnum::EAST, f);
    door(e, ExitDirEnum::EAST);

    // Two targets for one exit.
    const RoomId g = m.add(6, 16);
    const RoomId h = m.add(7, 17);
    const RoomId i = m.add(8, 18);
    both(g, ExitDirEnum::EAST, h);
    m.connect(g, ExitDirEnum::EAST, i);

    auto now = DoorTracker::Clock::time_point{};
    DoorTracker tracker{[&now]() { return now; }};
    const auto closed = DoorObservationEnum::CLOSED;
    const auto east = ExitDirEnum::EAST;
    const auto west = ExitDirEnum::WEST;
    const auto cellOf = [](const int x) { return Coordinate{x, 0, 0}; };
    const auto see = [&tracker](const int room, const char *exit) {
        return tracker.receive(roomInfo(room, exit));
    };
    const char *const eastClosed = R"({"e":{"id":1,"name":"gate","flags":["closed"]}})";
    const char *const westOpen = R"({"w":{"id":1,"name":"gate"}})";

    // A two-way door: both halves get the state, and animate together.
    auto changes = see(10, eastClosed);
    QCOMPARE(changes.size(), size_t{1});
    auto cells = resolveDoorCells(m.map, tracker, changes[0]);
    QCOMPARE(cells.size(), size_t{2});
    QVERIFY(cells[0] == (DoorCell{cellOf(0), east, closed, false}));
    QVERIFY(cells[1] == (DoorCell{cellOf(1), west, closed, false}));

    // The neighbour is seen later and open: it is newer, and both halves follow it.
    now += std::chrono::minutes(1);
    changes = see(11, westOpen);
    cells = resolveDoorCells(m.map, tracker, changes[0]);
    QCOMPARE(cells.size(), size_t{2});
    QVERIFY(cells[0] == (DoorCell{cellOf(1), west, DoorObservationEnum::OPEN, false}));
    QVERIFY(cells[1] == (DoorCell{cellOf(0), east, DoorObservationEnum::OPEN, false}));

    // The older side expires while the newer one is still fresh: the newer one keeps the door.
    now += DoorTracker::DOOR_TTL - std::chrono::seconds(30);
    const auto expired = tracker.expire();
    QCOMPARE(expired.size(), size_t{1});
    QVERIFY(expired[0] == (DoorChange{ServerRoomId{10}, east, std::nullopt, false}));
    cells = resolveDoorCells(m.map, tracker, expired[0]);
    QCOMPARE(cells.size(), size_t{2});
    QVERIFY(cells[0] == (DoorCell{cellOf(0), east, DoorObservationEnum::OPEN, false}));
    QVERIFY(cells[1] == (DoorCell{cellOf(1), west, DoorObservationEnum::OPEN, false}));

    // Then the newer one expires too: both halves are back to the map.
    now += std::chrono::minutes(1);
    const auto expired2 = tracker.expire();
    QCOMPARE(expired2.size(), size_t{1});
    cells = resolveDoorCells(m.map, tracker, expired2[0]);
    QCOMPARE(cells.size(), size_t{2});
    QVERIFY(!cells[0].state.has_value());
    QVERIFY(!cells[1].state.has_value());

    // One-way, a reverse that is not a door, and two targets: only the observed cell.
    for (const auto &[room, x] : {std::pair{12, 2}, std::pair{14, 4}, std::pair{16, 6}}) {
        changes = see(room, eastClosed);
        QCOMPARE(changes.size(), size_t{1});
        cells = resolveDoorCells(m.map, tracker, changes[0]);
        QCOMPARE(cells.size(), size_t{1});
        QVERIFY(cells[0] == (DoorCell{cellOf(x), east, closed, false}));
    }

    // Seen closed here, open from the other side, then closed here again (another player closed
    // it): the sighting must come out as a change, or both halves keep showing the open door.
    {
        DoorTracker t2{[&now]() { return now; }};
        QCOMPARE(t2.receive(roomInfo(10, eastClosed)).size(), size_t{1});
        now += std::chrono::minutes(1);
        changes = t2.receive(roomInfo(11, westOpen));
        QCOMPARE(changes.size(), size_t{1});
        cells = resolveDoorCells(m.map, t2, changes[0]);
        QVERIFY(cells[0].state == DoorObservationEnum::OPEN);
        now += std::chrono::minutes(1);
        const auto again = t2.receive(roomInfo(10, eastClosed));
        QCOMPARE(again.size(), size_t{1});
        cells = resolveDoorCells(m.map, t2, again[0]);
        QCOMPARE(cells.size(), size_t{2});
        QVERIFY(cells[0] == (DoorCell{cellOf(0), east, closed, false}));
        QVERIFY(cells[1] == (DoorCell{cellOf(1), west, closed, false}));
    }

    // A live change while standing in the room animates both halves together.
    {
        DoorTracker t3{[&now]() { return now; }};
        QCOMPARE(t3.receive(roomInfo(10, eastClosed)).size(), size_t{1});
        now += std::chrono::minutes(1);
        changes = t3.receive(roomInfo(10, R"({"e":{"id":1,"name":"gate"}})"));
        QCOMPARE(changes.size(), size_t{1});
        cells = resolveDoorCells(m.map, t3, changes[0]);
        QCOMPARE(cells.size(), size_t{2});
        QVERIFY(cells[0] == (DoorCell{cellOf(0), east, DoorObservationEnum::OPEN, true}));
        QVERIFY(cells[1] == (DoorCell{cellOf(1), west, DoorObservationEnum::OPEN, true}));
    }

    // Not on the map at all: nothing to draw.
    changes = see(99, eastClosed);
    QVERIFY(resolveDoorCells(m.map, tracker, changes[0]).empty());
}

void TestProxy::doorTrackerUpdateTest()
{
    auto now = DoorTracker::Clock::time_point{};
    DoorTracker tracker{[&now]() { return now; }};
    const auto update = [](const char *json) {
        return GmcpMessage::fromRawBytes(QByteArray{"Room.UpdateExits "} + json);
    };
    const ServerRoomId r{5};
    const auto east = ExitDirEnum::EAST;

    // It names no room, so before any Room.Info there is nothing to apply it to.
    QVERIFY(tracker.receive(update(R"({"e":{"name":"gate"}})")).empty());

    QCOMPARE(tracker.receive(roomInfo(5, R"({"e":{"id":6,"name":"gate","flags":["closed"]}})"))
                 .size(),
             size_t{1});
    now += std::chrono::minutes(1);

    // Opening the door while standing here: a live change, so it animates.
    auto changes = tracker.receive(update(R"({"e":{"flags":[],"name":"gate"}})"));
    QCOMPARE(changes.size(), size_t{1});
    QVERIFY(changes[0] == (DoorChange{r, east, DoorObservationEnum::OPEN, true}));
    QCOMPARE(tracker.get(r, east).value(), DoorObservationEnum::OPEN);

    // Only the exits that changed are listed; the others keep what they had.
    changes = tracker.receive(update(R"({"e":{"flags":["closed"],"name":"gate"},"n":{"id":7}})"));
    QCOMPARE(changes.size(), size_t{1});
    QVERIFY(changes[0] == (DoorChange{r, east, DoorObservationEnum::CLOSED, true}));

    // The door is destroyed, or the exit removed: forgotten, so the map's own look applies.
    changes = tracker.receive(update(R"({"e":false})"));
    QCOMPARE(changes.size(), size_t{1});
    QVERIFY(changes[0] == (DoorChange{r, east, std::nullopt, false}));
    QVERIFY(!tracker.get(r, east).has_value());
    QVERIFY(tracker.receive(update(R"({"e":false})")).empty());

    // After moving on it applies to the new room.
    QCOMPARE(tracker.receive(roomInfo(9, R"({"w":{"id":5,"name":"gate"}})")).size(), size_t{1});
    changes = tracker.receive(update(R"({"w":{"flags":["broken"],"name":"gate"}})"));
    QCOMPARE(changes.size(), size_t{1});
    QVERIFY(changes[0]
            == (DoorChange{ServerRoomId{9}, ExitDirEnum::WEST, DoorObservationEnum::BROKEN, true}));

    // Malformed: ignored.
    QVERIFY(tracker.receive(GmcpMessage::fromRawBytes("Room.UpdateExits null")).empty());
}

void TestProxy::doorTrackerExpiryTest()
{
    auto now = DoorTracker::Clock::time_point{};
    DoorTracker tracker{[&now]() { return now; }};
    const ServerRoomId r{5};
    const auto east = ExitDirEnum::EAST;
    const char *const closed = R"({"e":{"id":6,"name":"gate","flags":["closed"]}})";
    const char *const open = R"({"e":{"id":6,"name":"gate"}})";

    QVERIFY(tracker.receive(roomInfo(5, closed)).size() == 1);
    // Just under 60 minutes: still known. At 60: gone.
    now += DoorTracker::DOOR_TTL - std::chrono::seconds(1);
    QVERIFY(tracker.get(r, east).has_value());
    QVERIFY(tracker.expire().empty());
    now += std::chrono::seconds(1);
    QVERIFY(!tracker.get(r, east).has_value());
    const auto expired = tracker.expire();
    QCOMPARE(expired.size(), size_t{1});
    QVERIFY(expired[0] == (DoorChange{r, east, std::nullopt, false}));
    QCOMPARE(tracker.size(), size_t{0});

    // Seen again after the reset, still standing in the room: the old state is stale, so snap.
    auto changes = tracker.receive(roomInfo(5, open));
    QVERIFY(changes[0] == (DoorChange{r, east, DoorObservationEnum::OPEN, false}));

    // A stale entry that expire() has not collected yet also snaps instead of animating.
    now += DoorTracker::DOOR_TTL;
    changes = tracker.receive(roomInfo(5, closed));
    QVERIFY(changes[0] == (DoorChange{r, east, DoorObservationEnum::CLOSED, false}));

    // Observing again refreshes the clock.
    now += DoorTracker::DOOR_TTL - std::chrono::minutes(1);
    QCOMPARE(tracker.receive(roomInfo(5, closed)).size(), size_t{1});
    now += DoorTracker::DOOR_TTL - std::chrono::minutes(1);
    QVERIFY(tracker.get(r, east).has_value());

    // A reset forgets everything.
    const auto gone = tracker.reset();
    QCOMPARE(gone.size(), size_t{1});
    QVERIFY(!tracker.get(r, east).has_value());
}

QTEST_MAIN(TestProxy)
