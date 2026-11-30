/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Deskflow Developers
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2014 - 2016 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include <QTest>

class ServerTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void initTestCase();
  void SwitchToComputerInfo_alloc_computer();
  void KeyboardBroadcastInfo_alloc_stateAndComputers();
  void edgeClick_disabledAutoSwitches();
  void edgeClick_armsAndSwitchesOnLeftClick();
  void edgeClick_switchesOnRightClickAndIgnoresMiddleClick();
  void edgeClick_jitterStaysArmedAndDetachClears();
  void edgeClick_doesNotArmWhenMouseButtonHeld();
  void edgeClick_respectsSwitchCornersAndCornerDualAxis();
  void edgeClick_clientToServerRemainsAutomatic();
  void edgeClick_clientDisconnectClearsArmedState();
  void edgeClick_droppedButtonUpDoesNotSwallowNextClientClick();
};
