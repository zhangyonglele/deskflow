/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Deskflow Developers
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2014 - 2016 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ServerTests.h"

#include "arch/Arch.h"
#include "base/DirectionTypes.h"
#include "base/Event.h"
#include "base/IEventQueue.h"
#include "base/Log.h"
#include "common/ExitCodes.h"
#include "common/Settings.h"
#include "deskflow/Computer.h"
#include "deskflow/IPlatformComputer.h"
#include "deskflow/OptionTypes.h"
#include "server/BaseClientProxy.h"
#include "server/Config.h"
#include "server/PrimaryClient.h"
#include "server/Server.h"

#include <QTemporaryDir>

#include <deque>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace {

class DispatchingEventQueue : public IEventQueue
{
public:
  EventQueueTimer *newOneShotTimer(double, void *) override
  {
    return reinterpret_cast<EventQueueTimer *>(++m_nextTimerId);
  }

  EventQueueTimer *newTimer(double, void *) override
  {
    return reinterpret_cast<EventQueueTimer *>(++m_nextTimerId);
  }

  bool getEvent(Event &, double) override
  {
    return false;
  }

  int loop() override
  {
    return s_exitSuccess;
  }

  void adoptBuffer(IEventQueueBuffer *) override
  {
  }

  void removeHandlers(void *target) override
  {
    for (auto it = m_handlers.begin(); it != m_handlers.end();) {
      if (it->first.second == target) {
        it = m_handlers.erase(it);
      } else {
        ++it;
      }
    }
  }

  void addHandler(EventTypes type, void *target, const EventHandler &handler) override
  {
    m_handlers[{type, target}] = handler;
  }

  void addEvent(Event &&event) override
  {
    if ((event.getFlags() & Event::EventFlags::DeliverImmediately) != 0) {
      dispatchEvent(event);
      Event::deleteData(event);
      return;
    }
    m_queue.emplace_back(std::move(event));
  }

  void removeHandler(EventTypes type, void *target) override
  {
    m_handlers.erase({type, target});
  }

  bool dispatchEvent(const Event &event) override
  {
    if (auto it = m_handlers.find({event.getType(), event.getTarget()}); it != m_handlers.end()) {
      it->second(event);
      return true;
    }
    return false;
  }

  void deleteTimer(EventQueueTimer *) override
  {
  }

  void waitForReady() const override
  {
  }

  void *getSystemTarget() override
  {
    return this;
  }

  void drain()
  {
    while (!m_queue.empty()) {
      Event event = std::move(m_queue.front());
      m_queue.pop_front();
      dispatchEvent(event);
      Event::deleteData(event);
    }
  }

private:
  using Key = std::pair<EventTypes, void *>;
  std::map<Key, EventHandler> m_handlers;
  std::deque<Event> m_queue;
  uintptr_t m_nextTimerId = 0;
};

class FakePrimaryPlatformComputer : public IPlatformComputer
{
public:
  explicit FakePrimaryPlatformComputer(const IEventQueue *events) : IPlatformComputer(events)
  {
  }

  // IComputer
  void *getEventTarget() const override
  {
    return const_cast<FakePrimaryPlatformComputer *>(this);
  }
  bool getClipboard(ClipboardID, IClipboard *) const override
  {
    return false;
  }
  void getShape(int32_t &x, int32_t &y, int32_t &width, int32_t &height) const override
  {
    x = m_x;
    y = m_y;
    width = m_w;
    height = m_h;
  }
  void getCursorPos(int32_t &x, int32_t &y) const override
  {
    x = m_cursorX;
    y = m_cursorY;
  }

  // IPrimaryComputer
  void reconfigure(uint32_t activeSides) override
  {
    m_activeSides = activeSides;
  }
  uint32_t activeSides() override
  {
    return m_activeSides;
  }
  void setSwitchOnEdgeClick(bool enabled) override
  {
    m_switchOnEdgeClick = enabled;
  }
  void setEdgeClickArmed(bool armed, uint32_t armedSides, int32_t detachThreshold) override
  {
    m_edgeClickArmed = armed;
    m_edgeClickArmedSides = armedSides;
    m_edgeClickDetachThreshold = detachThreshold;
  }
  void warpCursor(int32_t x, int32_t y) override
  {
    m_cursorX = x;
    m_cursorY = y;
  }
  uint32_t registerHotKey(KeyID, KeyModifierMask) override
  {
    return ++m_nextHotKeyId;
  }
  void unregisterHotKey(uint32_t) override
  {
  }
  void fakeInputBegin() override
  {
  }
  void fakeInputEnd() override
  {
  }
  int32_t getJumpZoneSize() const override
  {
    return m_jumpZoneSize;
  }
  bool isAnyMouseButtonDown(uint32_t &buttonID) const override
  {
    if (m_mouseButtonDown) {
      buttonID = kButtonLeft;
      return true;
    }
    return false;
  }
  void getCursorCenter(int32_t &x, int32_t &y) const override
  {
    x = m_x + m_w / 2;
    y = m_y + m_h / 2;
  }

  // ISecondaryComputer
  void fakeMouseButton(ButtonID, bool) override
  {
  }
  void fakeMouseMove(int32_t, int32_t) override
  {
  }
  void fakeMouseRelativeMove(int32_t, int32_t) const override
  {
  }
  void fakeMouseWheel(ScrollDelta) const override
  {
  }

  // IKeyState
  void updateKeyMap() override
  {
  }
  void updateKeyState() override
  {
  }
  void setHalfDuplexMask(KeyModifierMask) override
  {
  }
  void fakeKeyDown(KeyID, KeyModifierMask, KeyButton, const std::string &) override
  {
  }
  bool fakeKeyRepeat(KeyID, KeyModifierMask, int32_t, KeyButton, const std::string &) override
  {
    return false;
  }
  bool fakeKeyUp(KeyButton) override
  {
    return false;
  }
  void fakeAllKeysUp() override
  {
  }
  bool fakeCtrlAltDel() override
  {
    return false;
  }
  bool isKeyDown(KeyButton) const override
  {
    return false;
  }
  KeyModifierMask getActiveModifiers() const override
  {
    return 0;
  }
  KeyModifierMask pollActiveModifiers() const override
  {
    return 0;
  }
  int32_t pollActiveGroup() const override
  {
    return 0;
  }
  void pollPressedKeys(KeyButtonSet &) const override
  {
  }

  // IPlatformComputer
  void enable() override
  {
  }
  void disable() override
  {
  }
  void enter() override
  {
  }
  bool canLeave() override
  {
    return true;
  }
  void leave() override
  {
  }
  bool setClipboard(ClipboardID, const IClipboard *) override
  {
    return true;
  }
  void checkClipboards() override
  {
  }
  void openScreensaver(bool) override
  {
  }
  void closeScreensaver() override
  {
  }
  void screensaver(bool) override
  {
  }
  void resetOptions() override
  {
  }
  void setOptions(const OptionsList &) override
  {
  }
  void setSequenceNumber(uint32_t) override
  {
  }
  bool isPrimary() const override
  {
    return true;
  }
  std::string getSecureInputApp() const override
  {
    return {};
  }
  void handleSystemEvent(const Event &) override
  {
  }

  int32_t m_x = 0;
  int32_t m_y = 0;
  int32_t m_w = 1920;
  int32_t m_h = 1080;
  int32_t m_cursorX = 960;
  int32_t m_cursorY = 540;
  int32_t m_jumpZoneSize = 1;
  uint32_t m_activeSides = 0;
  uint32_t m_nextHotKeyId = 0;
  bool m_mouseButtonDown = false;
  bool m_switchOnEdgeClick = false;
  bool m_edgeClickArmed = false;
  uint32_t m_edgeClickArmedSides = 0;
  int32_t m_edgeClickDetachThreshold = 1;
};

class FakeClientProxy : public BaseClientProxy
{
public:
  explicit FakeClientProxy(const std::string &name) : BaseClientProxy(name)
  {
  }

  void *getEventTarget() const override
  {
    return const_cast<FakeClientProxy *>(this);
  }
  bool getClipboard(ClipboardID, IClipboard *) const override
  {
    return false;
  }
  void getShape(int32_t &x, int32_t &y, int32_t &width, int32_t &height) const override
  {
    x = 0;
    y = 0;
    width = 1920;
    height = 1080;
  }
  void getCursorPos(int32_t &x, int32_t &y) const override
  {
    x = 960;
    y = 540;
  }
  void enter(int32_t xAbs, int32_t yAbs, uint32_t, KeyModifierMask, bool) override
  {
    ++m_enterCount;
    m_entered = true;
    m_lastEnterX = xAbs;
    m_lastEnterY = yAbs;
  }
  bool leave() override
  {
    ++m_leaveCount;
    m_entered = false;
    return true;
  }
  void setClipboard(ClipboardID, const IClipboard *) override
  {
  }
  void grabClipboard(ClipboardID) override
  {
  }
  void setClipboardDirty(ClipboardID, bool) override
  {
  }
  void keyDown(KeyID, KeyModifierMask, KeyButton, const std::string &) override
  {
  }
  void keyRepeat(KeyID, KeyModifierMask, int32_t, KeyButton, const std::string &) override
  {
  }
  void keyUp(KeyID, KeyModifierMask, KeyButton) override
  {
  }
  void mouseDown(ButtonID id) override
  {
    m_mouseDowns.push_back(id);
  }
  void mouseUp(ButtonID id) override
  {
    m_mouseUps.push_back(id);
  }
  void mouseMove(int32_t, int32_t) override
  {
  }
  void mouseRelativeMove(int32_t, int32_t) override
  {
  }
  void mouseWheel(int32_t, int32_t) override
  {
  }
  void screensaver(bool) override
  {
  }
  void resetOptions() override
  {
  }
  void setOptions(const OptionsList &) override
  {
  }
  void sendDragInfo(uint32_t, const char *, size_t) override
  {
  }
  void fileChunkSending(uint8_t, char *, size_t) override
  {
  }
  std::string getSecureInputApp() const override
  {
    return {};
  }
  void secureInputNotification(const std::string &) const override
  {
  }
  deskflow::IStream *getStream() const override
  {
    return nullptr;
  }

  int m_enterCount = 0;
  int m_leaveCount = 0;
  bool m_entered = false;
  int32_t m_lastEnterX = -1;
  int32_t m_lastEnterY = -1;
  std::vector<ButtonID> m_mouseDowns;
  std::vector<ButtonID> m_mouseUps;
};

struct EdgeClickHarness
{
  DispatchingEventQueue events;
  deskflow::server::Config config{&events};
  FakePrimaryPlatformComputer *platform = nullptr;
  std::unique_ptr<deskflow::Computer> computer;
  std::unique_ptr<PrimaryClient> primaryClient;
  std::unique_ptr<Server> server;
  FakeClientProxy *client = nullptr;

  explicit EdgeClickHarness(bool enableEdgeClick, uint32_t switchCorners = s_noCornerMask, int32_t cornerSize = 0)
  {
    const auto serverName = QStringLiteral("win-server");
    Settings::setValue(
        Settings::Computer::SwitchCornerTopLeft.arg(serverName), (switchCorners & s_topLeftCornerMask) != 0
    );
    Settings::setValue(
        Settings::Computer::SwitchCornerTopRight.arg(serverName), (switchCorners & s_topRightCornerMask) != 0
    );
    Settings::setValue(
        Settings::Computer::SwitchCornerBottomLeft.arg(serverName), (switchCorners & s_bottomLeftCornerMask) != 0
    );
    Settings::setValue(
        Settings::Computer::SwitchCornerBottomRight.arg(serverName), (switchCorners & s_bottomRightCornerMask) != 0
    );
    Settings::setValue(Settings::Computer::SwitchCornerSize.arg(serverName), cornerSize);

    config.addComputer("win-server");
    config.addComputer("mac-client");
    config.connect("win-server", Direction::Right, 0.0f, 1.0f, "mac-client", 0.0f, 1.0f);
    config.connect("mac-client", Direction::Left, 0.0f, 1.0f, "win-server", 0.0f, 1.0f);
    config.addOption("", kOptionClipboardSharing, 0);
    config.addOption("", kOptionDisableLockToComputer, 0);
    config.addOption("", kOptionComputerSwitchOnEdgeClick, enableEdgeClick ? 1 : 0);

    platform = new FakePrimaryPlatformComputer(&events);
    computer = std::make_unique<deskflow::Computer>(platform, &events);
    primaryClient = std::make_unique<PrimaryClient>("win-server", computer.get());
    server = std::make_unique<Server>(config, primaryClient.get(), computer.get(), &events);

    client = new FakeClientProxy("mac-client");
    server->adoptClient(client);
    events.drain();
  }

  ~EdgeClickHarness()
  {
    if (client != nullptr) {
      disconnectClient();
    }
    server.reset();
    primaryClient.reset();
    computer.reset();
  }

  void disconnectClient()
  {
    if (client == nullptr) {
      return;
    }
    auto *target = client;
    client = nullptr;
    events.addEvent(Event(EventTypes::ClientProxyDisconnected, target));
    events.drain();
  }

  void movePrimary(int32_t x, int32_t y)
  {
    events.addEvent(Event(
        EventTypes::PrimaryComputerMotionOnPrimary, primaryClient->getEventTarget(),
        IPrimaryComputer::MotionInfo::alloc(x, y)
    ));
    events.drain();
  }

  void moveSecondary(int32_t dx, int32_t dy)
  {
    events.addEvent(Event(
        EventTypes::PrimaryComputerMotionOnSecondary, primaryClient->getEventTarget(),
        IPrimaryComputer::MotionInfo::alloc(dx, dy)
    ));
    events.drain();
  }

  void buttonDown(ButtonID id)
  {
    events.addEvent(Event(
        EventTypes::PrimaryComputerButtonDown, primaryClient->getEventTarget(),
        IPrimaryComputer::ButtonInfo::alloc(id, 0)
    ));
    events.drain();
  }

  void buttonUp(ButtonID id)
  {
    events.addEvent(Event(
        EventTypes::PrimaryComputerButtonUp, primaryClient->getEventTarget(), IPrimaryComputer::ButtonInfo::alloc(id, 0)
    ));
    events.drain();
  }
};

} // namespace

void ServerTests::initTestCase()
{
  static QTemporaryDir tempDir;
  Settings::setSettingsFile(tempDir.filePath(QStringLiteral("ServerTests.conf")));
  Settings::setStateFile(tempDir.filePath(QStringLiteral("ServerTests.state")));
  static Arch arch;
  arch.init();
  static Log log;
}

void ServerTests::SwitchToComputerInfo_alloc_computer()
{
  auto actual = new Server::SwitchToComputerInfo("test");
  QCOMPARE(actual->m_computer, "test");
  delete actual;
}

void ServerTests::KeyboardBroadcastInfo_alloc_stateAndComputers()
{
  auto info = new Server::KeyboardBroadcastInfo(Server::KeyboardBroadcastInfo::State::kOn, "test");
  QCOMPARE(info->m_state, Server::KeyboardBroadcastInfo::State::kOn);
  QCOMPARE(info->m_computers, "test");
  delete info;
}

void ServerTests::edgeClick_disabledAutoSwitches()
{
  EdgeClickHarness h(false);
  QCOMPARE(h.platform->m_switchOnEdgeClick, false);

  h.movePrimary(1919, 540);
  QCOMPARE(h.client->m_enterCount, 1);
  QVERIFY(h.client->m_entered);
  QCOMPARE(h.platform->m_edgeClickArmed, false);
}

void ServerTests::edgeClick_armsAndSwitchesOnLeftClick()
{
  EdgeClickHarness h(true);
  QCOMPARE(h.platform->m_switchOnEdgeClick, true);

  // Hit right edge: arm without switching
  h.movePrimary(1919, 500);
  QCOMPARE(h.client->m_enterCount, 0);
  QCOMPARE(h.platform->m_edgeClickArmed, true);
  QCOMPARE(h.platform->m_edgeClickArmedSides, static_cast<uint32_t>(DirectionMask::RightMask));
  QCOMPARE(h.platform->m_edgeClickDetachThreshold, 4);

  // Slide vertically along the edge: stay armed and update target Y
  h.movePrimary(1919, 620);
  QCOMPARE(h.client->m_enterCount, 0);
  QCOMPARE(h.platform->m_edgeClickArmed, true);

  // Left click triggers switch; Down & matching Up are not forwarded to client
  h.buttonDown(kButtonLeft);
  QCOMPARE(h.client->m_enterCount, 1);
  QVERIFY(h.client->m_entered);
  QCOMPARE(h.client->m_lastEnterY, 620);
  QCOMPARE(h.platform->m_edgeClickArmed, false);
  QVERIFY(h.client->m_mouseDowns.empty());

  h.buttonUp(kButtonLeft);
  QVERIFY(h.client->m_mouseUps.empty());

  // Subsequent normal click on client IS forwarded
  h.buttonDown(kButtonLeft);
  h.buttonUp(kButtonLeft);
  QCOMPARE(h.client->m_mouseDowns.size(), static_cast<size_t>(1));
  QCOMPARE(h.client->m_mouseUps.size(), static_cast<size_t>(1));
  QCOMPARE(h.client->m_mouseDowns.front(), kButtonLeft);
  QCOMPARE(h.client->m_mouseUps.front(), kButtonLeft);
}

void ServerTests::edgeClick_switchesOnRightClickAndIgnoresMiddleClick()
{
  EdgeClickHarness h(true);

  h.movePrimary(1919, 400);
  QCOMPARE(h.platform->m_edgeClickArmed, true);

  // Middle click does not trigger edge-click switch
  h.buttonDown(kButtonMiddle);
  h.buttonUp(kButtonMiddle);
  QCOMPARE(h.client->m_enterCount, 0);
  QCOMPARE(h.platform->m_edgeClickArmed, true);

  // Right click triggers edge-click switch and swallows paired Up
  h.buttonDown(kButtonRight);
  QCOMPARE(h.client->m_enterCount, 1);
  QVERIFY(h.client->m_entered);
  QCOMPARE(h.platform->m_edgeClickArmed, false);
  QVERIFY(h.client->m_mouseDowns.empty());

  h.buttonUp(kButtonRight);
  QVERIFY(h.client->m_mouseUps.empty());
}

void ServerTests::edgeClick_jitterStaysArmedAndDetachClears()
{
  EdgeClickHarness h(true);

  h.movePrimary(1919, 400);
  QCOMPARE(h.platform->m_edgeClickArmed, true);

  // Small 2px jitter away from edge stays armed (detachThreshold = 4)
  h.movePrimary(1917, 400);
  QCOMPARE(h.platform->m_edgeClickArmed, true);

  // Moving 4px away from edge (x = 1915 < 1920 - 4) disarms
  h.movePrimary(1915, 400);
  QCOMPARE(h.platform->m_edgeClickArmed, false);

  // Clicking after disarming does not switch
  h.buttonDown(kButtonLeft);
  h.buttonUp(kButtonLeft);
  QCOMPARE(h.client->m_enterCount, 0);
}

void ServerTests::edgeClick_doesNotArmWhenMouseButtonHeld()
{
  EdgeClickHarness h(true);
  h.platform->m_mouseButtonDown = true;

  h.movePrimary(1919, 500);
  QCOMPARE(h.platform->m_edgeClickArmed, false);
  QCOMPARE(h.client->m_enterCount, 0);
}

void ServerTests::edgeClick_respectsSwitchCornersAndCornerDualAxis()
{
  // Case 1: TopRight corner is locked -> must not arm inside corner
  {
    EdgeClickHarness h(true, s_topRightCornerMask, 50);
    h.movePrimary(1919, 500);
    QCOMPARE(h.platform->m_edgeClickArmed, true);

    h.movePrimary(1919, 10);
    QCOMPARE(h.platform->m_edgeClickArmed, false);

    h.buttonDown(kButtonLeft);
    h.buttonUp(kButtonLeft);
    QCOMPARE(h.client->m_enterCount, 0);
  }

  // Case 2: TopRight corner is NOT locked; Right has neighbor, Top does not.
  // Moving to (1919, 0) must remain armed on Right (not wiped out by Top having no neighbor).
  {
    EdgeClickHarness h(true);
    h.movePrimary(1919, 0);
    QCOMPARE(h.platform->m_edgeClickArmed, true);
    QCOMPARE(h.platform->m_edgeClickArmedSides, static_cast<uint32_t>(DirectionMask::RightMask));
  }
}

void ServerTests::edgeClick_clientToServerRemainsAutomatic()
{
  EdgeClickHarness h(true);

  // Switch Server -> Client via edge click
  h.movePrimary(1919, 500);
  h.buttonDown(kButtonLeft);
  h.buttonUp(kButtonLeft);
  QVERIFY(h.client->m_entered);

  // Moving past client's left edge returns to server automatically (no click needed)
  h.moveSecondary(-10, 0);
  QVERIFY(!h.client->m_entered);
  QCOMPARE(h.client->m_leaveCount, 1);
}

void ServerTests::edgeClick_clientDisconnectClearsArmedState()
{
  EdgeClickHarness h(true);

  h.movePrimary(1919, 500);
  QCOMPARE(h.platform->m_edgeClickArmed, true);

  h.disconnectClient();
  QCOMPARE(h.platform->m_edgeClickArmed, false);

  // Clicking after target client disconnects must be safe
  h.buttonDown(kButtonLeft);
  h.buttonUp(kButtonLeft);
}

void ServerTests::edgeClick_droppedButtonUpDoesNotSwallowNextClientClick()
{
  EdgeClickHarness h(true);

  h.movePrimary(1919, 500);
  h.buttonDown(kButtonLeft);
  QVERIFY(h.client->m_entered);

  // Simulate ButtonUp getting flushed during cursor warp (never delivered to Server).
  // Next normal left click on client must deliver BOTH Down and Up.
  h.buttonDown(kButtonLeft);
  h.buttonUp(kButtonLeft);
  QCOMPARE(h.client->m_mouseDowns.size(), static_cast<size_t>(1));
  QCOMPARE(h.client->m_mouseUps.size(), static_cast<size_t>(1));
  QCOMPARE(h.client->m_mouseDowns.front(), kButtonLeft);
  QCOMPARE(h.client->m_mouseUps.front(), kButtonLeft);
}

QTEST_MAIN(ServerTests)
