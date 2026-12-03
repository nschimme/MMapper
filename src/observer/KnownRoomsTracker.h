#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/macros.h"
#include "../map/DiscoveredExit.h"
#include "../proxy/GmcpMessage.h"
#include "KnownRooms.h"

#include <functional>
#include <memory>
#include <optional>

#include <QObject>
#include <QString>

// Session-scoped owner of the character's known-room history. Like RemoteEdit, it is created by
// MainWindow, is fed GMCP by MainWindow, and talks to the MUD through sig_sendGmcp, which the
// Proxy connects for the lifetime of a connection. GameObserver stays a thin signal hub.
//
// The tracker starts disabled: while disabled it requests nothing from the server (the full
// list takes a minute or more) and writes no files.
class DiscoveredExitsStore;

class NODISCARD_QOBJECT KnownRoomsTracker final : public QObject
{
    Q_OBJECT

public:
    struct NODISCARD StoreLocation final
    {
        QString directory;
        QString server;
    };
    // Where this connection's history lives. The default uses the configured server and Qt's
    // data location; tests inject a temporary directory. No location means no persistence.
    using Locator = std::function<std::optional<StoreLocation>()>;
    NODISCARD static std::optional<StoreLocation> defaultLocation();

private:
    KnownRooms m_known;
    Locator m_locator;
    bool m_enabled = false;
    // Secret exits found by the current character. Unlike known rooms the server cannot re-send
    // these, so they are only ever added to: a completed room list or a server omitting a
    // hidden exit never removes one.
    DiscoveredExits m_exits;
    uint64_t m_exitsRevision = 0;
    std::unique_ptr<DiscoveredExitsStore> m_exitStore;
    QString m_exitCharacter;
    // The room of the last Room.Info, which a Room.UpdateExits (it names no room) is about.
    std::optional<ServerRoomId> m_lastRoom;

    void configureFromConnection();
    void afterChange(uint64_t previousRevision, bool request);
    void followCharacter();
    void recordHiddenExits(const GmcpMessage &msg);
    void sendRequest();

public:
    explicit KnownRoomsTracker(QObject *parent, Locator locator = &defaultLocation);
    ~KnownRoomsTracker() final;

public:
    NODISCARD const KnownRooms::Snapshot &getSnapshot() const { return m_known.getSnapshot(); }
    NODISCARD bool isEnabled() const { return m_enabled; }
    NODISCARD const DiscoveredExits &getDiscoveredExits() const { return m_exits; }
    // Bumped whenever the set of discovered exits changes (including a character switch).
    NODISCARD uint64_t getExitsRevision() const { return m_exitsRevision; }
    void setEnabled(bool enabled);

    void onConnected();
    void onDisconnected();
    // The player's own client sent Core.Supports.Set: MUME may drop Room.Known and a list in
    // transfer, so ask again (a no-op while the tracker is disabled or no character is known).
    void onClientSupportsSet();

public slots:
    void slot_parseGmcpInput(const GmcpMessage &msg);

signals:
    // Sent to MUME by the Proxy.
    void sig_sendGmcp(const GmcpMessage &msg);
    // The snapshot's revision changed.
    void sig_changed();
    // A secret exit was found, or the set was swapped for another character's.
    void sig_exitsChanged();
    // The identified character changed, including being cleared on disconnect.
    void sig_characterChanged();
    // Enabled, but the character has no usable saved history (the first list will be slow).
    void sig_cacheMissing();
};
