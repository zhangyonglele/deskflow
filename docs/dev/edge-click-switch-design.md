# Server 端边缘吸附 + 点击切屏技术方案（Edge-Click Switch）

> **状态**：v1 具体设计 & 落地实现  
> **分支**：`feat/edge-click-switch`  
> **适用范围**：Deskflow Server（`Server -> Client` 切屏方向）；v1 重点打通 **Windows Server + macOS Client** 实机闭环（客户端零改动，100% 协议兼容）

---

## 1. 背景与痛点

当前 Deskflow 的多屏切换机制默认是**自动触发**的：当光标在 Server（Primary）屏幕移动并进入与 Client 相邻一侧的 Jump Zone（默认宽度 `1px`）时，系统立即（或在满足 `SwitchDelay` / `SwitchDoubleTap` 后）将控制权切换至 Client。

在实际使用中，这带来以下高频误触痛点：

1. 操作 Server 屏幕边缘 UI（如最大化窗口右侧滚动条、右上角关闭按钮、侧边 Dock / 任务栏）时，光标很容易意外滑入 Client 屏幕。
2. 现有的 `SwitchDelay`（停留延时）和 `SwitchDoubleTap`（双撞边）虽然能缓解误触，但仍属于“纯移动触发”——在边缘微调鼠标或停留查看内容时依然容易误切，或者操作节奏不直观。
3. 键盘热键切屏（`switchToScreen` / `switchInDirection`）虽然精确，但需要双手离开鼠标或记忆组合键，打断纯鼠标操作流。

**目标体验**：在 **Server → Client** 切屏时，增加一种可选模式——光标移动到相邻 Client 的屏幕边缘时**不再自动切走，而是吸附/停靠在 Server 屏幕边缘**，仅当用户**主动点击鼠标左键或右键**时才切换至目标 Client；鼠标移离边缘则自动解除吸附。

---

## 2. 需求定义与交互规范

### 2.1 核心行为

| 场景 | 预期行为 |
| :--- | :--- |
| 光标在 Server 屏幕向**已连接 Client 所在边缘**移动，进入 Jump Zone | **不自动切屏**；进入「边缘吸附 / 待点击切换（Edge-Armed）」状态，记录目标 Client、方向及映射后的目标坐标。 |
| 处于吸附状态时，**点击鼠标左键（`kButtonLeft`）或右键（`kButtonRight`）** | 触发切屏至目标 Client 的对应边缘位置；本次触发切换的点击事件**不转发给 Client**，且在支持拦截的平台上**吞掉（不穿透给 Server 本机应用）**。 |
| 处于吸附状态时，光标**移离屏幕边缘**（超过脱离阈值） | 退出吸附状态，恢复正常 Server 本地操作，不切屏。 |
| 光标在**已按下鼠标按键**状态下拖到边缘（例如拖拽窗口、框选文字） | **不进入吸附状态，也不切屏**（保留原有 `isLockedToComputer()` 防拖拽误切语义）。 |
| 光标位于**死角（Switch Corners）**或 **ScrollLock 锁屏**状态 | **不进入吸附状态，也不切屏**（与现有锁定逻辑保持一致）。 |
| 光标向**无相邻 Client（或 Client 未连接）**的边缘移动 | 不进入吸附状态，保持正常本地行为。 |
| **Client → Server** 或 **Client → Client** 方向 | 默认**保持原有自动切屏**行为（不受本模式阻塞，确保从 Client 滑回 Server 依然顺滑）。 |
| 快捷键切屏（`switchToScreen` / `switchInDirection` / `toggleScreen`） | 不受影响，直接跳转并清除当前吸附状态。 |

### 2.2 与现有切换选项的优先级关系

* 本功能作为独立开关选项（默认关闭，保持 100% 向后兼容）。
* 开启本模式后，对于 `Server -> Client` 方向：
  * 跳过 `SwitchDelay` 自动延时切屏与 `SwitchDoubleTap` 双撞边切屏（避免多种触发器冲突）；
  * 仍遵守 `SwitchCorners`（死角锁定）和 `isLockedToComputer()`（锁屏 / 拖拽中锁定）。
* 在 GUI 配置界面中，可在 `Advanced -> Switching` 分组中提供对应复选框，并清晰说明其仅作用于从本机（Server）切往客户端（Client）。

### 2.3 “吸附”手感的两个演进档位

本方案将“吸附”拆分为 **MVP 档位** 和 **增强档位**，支持平滑演进：

1. **MVP（边缘停靠 / Edge Latch）**：
   * 光标到达屏幕边缘（`zoneSize = 1px`）后，物理屏幕边界自然阻挡光标越界，逻辑上进入 `Armed` 吸附态。
   * 光标离开边缘超过脱离距离（例如 `detachThreshold = 4px` 或 `jumpZoneSize`）即退出吸附态。
2. **增强版（磁吸阻尼 + 边缘视觉提示）**：
   * **磁吸阻尼（可选）**：撞边后可要求反向拉动累积超过一定阈值（如 `8~16px`）才脱离吸附，减少手抖导致退出吸附态；或要求向外推一定余量（如持续抵边 `N` 像素 / `50ms`）才进入吸附态，避免仅轻触 1px 边缘滚动条就吞掉左键点击。
   * **视觉提示（可选）**：进入吸附态时，通过 IPC 通知 GUI 层在对应屏幕边缘绘制一条极细的高亮提示条（或半透明微浮标），明确反馈“已吸附，点击左/右键切至 `<ClientName>`”。

---

## 3. 架构与核心状态机设计

### 3.1 现有切屏与输入事件链路

核心代码路径：

* 主屏鼠标移动：`PlatformComputer -> PrimaryComputerMotionOnPrimary -> Server::handleMotionPrimaryEvent -> Server::onMouseMovePrimary` (`src/lib/server/Server.cpp`)
* 鼠标按键事件：`PlatformComputer -> PrimaryComputerButtonDown / Up -> InputFilter::handleEvent -> Server::handleButtonDownEvent / Up -> Server::onMouseDown / onMouseUp` (`src/lib/server/Server.cpp`)
* 切屏条件判定：`Server::isSwitchOkay` (`src/lib/server/Server.cpp`)
* 执行切屏：`Server::switchComputer` (`src/lib/server/Server.cpp`)

### 3.2 `Server` 边缘点击切屏状态机

在 `Server` 中新增轻量级状态机（仅当 `m_switchOnEdgeClick == true` 且 `m_active == m_primaryClient` 时生效）：

```mermaid
stateDiagram-v2
    [*] --> Idle

    Idle --> Armed : "onMouseMovePrimary 进入边缘 JumpZone\n且有已连接 neighbor\n且未处于死角/锁屏/按键拖拽中"
    Armed --> Armed : "沿同一边缘滑动\n(更新目标 client 与映射坐标 x, y)"
    Armed --> Idle : "移离边缘超过脱离阈值\n或进入死角 / 锁屏 / 客户端断开"
    Armed --> PendingClick : "收到 kButtonLeft 或 kButtonRight 的 ButtonDown"
    PendingClick --> Switched : "收到同一按钮的 ButtonUp\n(执行 switchComputer)"
    PendingClick --> Idle : "按下期间鼠标显著移离边缘(判定为拖拽/取消)\n或目标客户端断开"
    Switched --> Idle : "重置吸附状态(此时 m_active 变为目标 Client)"
```

> **为什么推荐在 `ButtonDown` 标记、`ButtonUp` 完成切换（或 `ButtonDown` 立即切换并丢弃配对的 `ButtonUp`）？**
>
> * **方案 1（推荐：`ButtonDown` 拦截记录 -> `ButtonUp` 触发 `switchComputer`）**：
>   * 优点：在 `ButtonUp` 时物理按键已经抬起，不存在按键未释放状态；不会向 Client 转发孤立的 `mouseUp`；用户按下后若反悔拖离边缘还能取消。
>   * 注意：必须在平台层把这对 `Down` + `Up` 一起吞掉，否则 `Down` 会点到 Server 边缘窗口。
> * **方案 2（`ButtonDown` 立即触发 `switchComputer` + 记录 `m_swallowNextButtonUp`）**：
>   * 优点：体感延迟最低（按下瞬间立刻切屏）。
>   * 注意：切屏后 `m_active` 已变为 Client，必须在 `Server::onMouseUp` 中过滤掉紧随其后的那个 `m_swallowNextButtonUp` 按钮抬起事件，且平台层需要同步吞掉 `Down`（切屏后处于 `RELAY_EVENTS` 模式，`Up` 天然不会穿透给 Server 本机）。
>
> **结论**：若追求**零误触 + 实现最清晰**，优先选用 **方案 2（按下即切 + 吞掉配对 `Up`）** 或 **方案 1（完整点击 `Down+Up` 后切）**；考虑到切屏瞬时响应手感，**方案 2** 体感更干脆，且切屏后平台层立即进入 `RELAY_EVENTS` 捕获模式，`Up` 天然不会泄漏到 Server 本机窗口！只需在 `Server::onMouseUp` 中丢弃一次对应的 `m_swallowButtonUp` 即可。

### 3.3 `Server` 新增成员与核心逻辑变更

在 `src/lib/server/Server.h` 中新增状态字段：

```cpp
// 是否启用“Server 边缘吸附 + 点击切屏”模式
bool m_switchOnEdgeClick = false;

// 当前是否处于边缘吸附（待点击切换）状态
bool m_edgeClickArmed = false;

// 吸附时缓存的目标切换信息
BaseClientProxy *m_edgeClickTarget = nullptr;
Direction m_edgeClickDir = Direction::NoDirection;
int32_t m_edgeClickTargetX = 0;
int32_t m_edgeClickTargetY = 0;

// 按下即切屏模式下，用于吞掉紧随其后的一次配对 ButtonUp，避免向 Client 发送孤立的释放事件
ButtonID m_swallowButtonUp = kButtonNone;
```

关键方法变更点（`src/lib/server/Server.cpp`）：

1. **`Server::processOptions()`**：
   * 读取 `kOptionComputerSwitchOnEdgeClick` 更新 `m_switchOnEdgeClick`。
   * 选项关闭时调用 `clearEdgeClickState()` 并通知平台层关闭拦截态。
2. **`Server::isSwitchOkay(...)`**：
   * 当 `m_switchOnEdgeClick && m_active == m_primaryClient` 时：
     * 先执行已有的 `newComputer == nullptr`、死角检测（`kOptionComputerSwitchCorners`）、锁屏检测（`isLockedToComputer()`——确保按住鼠标拖窗口到边缘时不会误触发）。
     * 若全部通过，**不返回 `true`**，而是进入吸附态：
       ```cpp
       armEdgeClick(newComputer, dir, x, y);
       return false;
       ```
3. **`Server::noSwitch(int32_t x, int32_t y)` & `Server::stopSwitch()`**：
   * 当光标移出 Jump Zone（且超过脱离距离）或调用 `stopSwitch()`、`forceLeaveClient()`、`handleClientDisconnected()` 时，调用 `clearEdgeClickState()` 清除吸附态，并同步通知平台层解除点击拦截。
4. **`Server::onMouseDown(ButtonID id)`**：
   * 若 `m_switchOnEdgeClick && m_active == m_primaryClient && m_edgeClickArmed`：
     * 仅响应左键（`kButtonLeft`）和右键（`kButtonRight`）。
     * 再次校验 `m_edgeClickTarget != nullptr`、目标仍在 `m_clientSet` 中、且 `!isLockedToComputerServer()`（注意：此处检查 `isLockedToComputerServer()` 而非 `isLockedToComputer()`，因为当前这次点击本身会导致 `isAnyMouseButtonDown()` 为 `true`！）。
     * 记录 `m_swallowButtonUp = id`，提取目标与坐标，调用 `clearEdgeClickState()`，再执行：
       ```cpp
       switchComputer(target, targetX, targetY, false);
       return;
       ```
5. **`Server::onMouseUp(ButtonID id)`**：
   * 若 `m_swallowButtonUp != kButtonNone && id == m_swallowButtonUp`：
     * 重置 `m_swallowButtonUp = kButtonNone` 并直接 `return`（不向 Client 转发孤立的 `mouseUp`）。

---

## 4. 平台层适配方案（含点击拦截与吸附）

为了让 Server 端处于吸附态时**能够可靠接收点击，且点击不会穿透误触本机边缘 UI**，需要在 `IPrimaryComputer` / `Computer` / `PrimaryClient` 中增加一个极简状态同步接口：

```cpp
// src/lib/deskflow/IPrimaryComputer.h
// 通知平台层当前是否处于“边缘吸附待点击切屏”状态（以及方向/是否拦截左右键）
virtual void setEdgeClickArmed(bool armed) {}
```

`Server` 在 `armEdgeClick()` / `clearEdgeClickState()` 状态变化时调用 `m_primaryClient->setEdgeClickArmed(armed)`。

### 4.1 Windows（`MSWindowsComputer` + `MSWindowsHook`）

* **现状**：
  * `MSWindowsHook.cpp` 的 `mouseHookHandler()` 在主屏模式（`kHOOK_WATCH_JUMP_ZONE`）下已经会向主线程发送 `DESKFLOW_MSG_MOUSE_BUTTON`（L549），但返回 `false`（放行给系统）。
  * Jump Zone 检测（`inside`）已在 `mouseHookHandler()` 的 `WM_MOUSEMOVE` 分支（L599-L619）完成。
* **改动方案**：
  1. 在 `MSWindowsHook` 中新增原子标志 `static std::atomic<bool> g_edgeClickArmed{false}`（及设置接口 `setEdgeClickArmed(bool)`）。
  2. 在 `mouseHookHandler()` 的按键分支（`WM_LBUTTONDOWN` / `WM_RBUTTONDOWN` / `WM_NCLBUTTONDOWN` / `WM_NCRBUTTONDOWN` 等）：
     * 当 `g_mode == kHOOK_WATCH_JUMP_ZONE && g_edgeClickArmed` 且当前为左键或右键按下时：
       * 照常 `PostThreadMessage(g_threadID, DESKFLOW_MSG_MOUSE_BUTTON, wParam, data)`；
       * **返回 `true`（吞掉本次按下事件，不穿透给 Windows 本地窗口）**。
     * 同时注意：在低级钩子中也可直接结合坐标判断是否仍在边缘 `inside`，防止主线程异步更新 `g_edgeClickArmed` 存在数毫秒竞态窗口（即：主线程负责确认有邻居/非死角，钩子再二次校验光标当前确实在边缘）。
  3. **竞态兜底**：若按下事件被钩子吞掉，但到达主线程时恰好吸附状态已取消（极小概率），需保证不产生永久按键状态错乱（由于吞掉了 `Down`，对应的 `Up` 即使放行也不会对本地窗口造成危害，或配对吞掉 `Up`）。

### 4.2 macOS（`OSXComputer.mm`）

* **现状**：
  * `OSXComputer::handleCGInputEvent()`（L1677-L1743）通过 `CGEventTap` 监听所有鼠标移动与点击，主屏时也会调用 `onMouseButton()` 发送 `PrimaryComputerButtonDown/Up`，并在 L1738 根据 `m_isOnComputer` 决定放行（`return event`）或拦截（`return nullptr`）。
* **改动方案**：
  1. 在 `OSXComputer` 中新增 `std::atomic<bool> m_edgeClickArmed{false}`。
  2. 在 `handleCGInputEvent()` 中：
     * 对于 `kCGEventLeftMouseDown` / `kCGEventRightMouseDown`：若 `m_isOnComputer && m_edgeClickArmed`，调用 `computer->onMouseButton(...)` 后直接 `return nullptr;`（吞掉事件，防止触发 macOS 边缘滚动条或右键菜单）。
     * 对于配对的 `Up` 事件：若切屏已生效，`m_isOnComputer` 已为 `false`，自然返回 `nullptr`；若切屏尚未完成，也可通过 `m_swallowNextMacButtonUp` 标志确保配对吞掉。

### 4.3 Linux Wayland（`EiComputer.cpp` + `PortalInputCapture.cpp`）

* **现状**：
  * Wayland 通过 `xdg-desktop-portal` 的 Pointer Barrier 检测撞边：光标碰到边缘后，合成器触发 `PortalInputCapture::handleActivated()` 并接管输入；此时所有鼠标移动和点击均通过 `libei` 发给 `EiComputer`，**天然不会穿透给本机应用**。
  * 但当前 `EiComputer::onMotionEvent()`（L908-L913）在 `m_isOnComputer == true` 时收到移动事件会立刻调用 `m_portalInputCapture->release()`，导致尚未点击就退出捕获。
* **改动方案**：
  1. 当 `m_edgeClickArmed == true` 且 `m_portalInputCapture->isActive()` 时：
     * **不立即 `release()`**，保持在 Portal 捕获态（光标视觉上自然停在屏幕边缘，天然实现“吸附”！）。
     * 在 `EiComputer::onMotionEvent()` 中累加反向位移（背离当前 barrier 方向的 `dx`/`dy`）：
       * 沿着边缘切向移动：更新 `m_cursorX` / `m_cursorY` 并上报 `PrimaryComputerMotionOnPrimary`（更新目标映射坐标）。
       * 背离边缘移动超过脱离阈值（如 `>= 6px`）：解除吸附，调用 `m_portalInputCapture->release(newX, newY)` 将光标平滑还给 Wayland 桌面。
     * 在捕获态收到 `EiComputer::onButtonEvent()` 左/右键按下：直接发给 `Server`，触发 `switchComputer`，后续无缝继续通过同一会话向 Client 转发事件！

### 4.4 Linux X11（`XWindowsComputer.cpp`）

* **现状**：
  * 主屏状态下 `m_window` 为 unmap 状态，`selectXIRawMotion()`（L1947-L1960）仅监听 `XI_RawMotion` 和 `XI_RawKeyRelease`，**收不到主屏鼠标点击**。
* **改动方案（分两级）**：
  * **基础版（可触发但点击会穿透）**：在 `selectXIRawMotion()` 中增加 `XI_RawButtonPress` / `XI_RawButtonRelease`，在 `handleSystemEvent()` 中转发为 `PrimaryComputerButtonDown/Up`。实现简单，但 `XI_RawButton*` 为只读通知，无法阻止事件发给下层 X11 窗口。
  * **完整版（可拦截点击不穿透）**：当进入吸附态（`setEdgeClickArmed(true)`）时，仅在光标所在屏幕边缘映射一个 `1px` 宽的 `InputOnly` 透明拦截窗口（或对该边缘进行 `XGrabButton` / 临时 `XGrabPointer`），收到左/右键后触发切换，光标离开边缘时立即 unmap / ungrab。

---

## 5. 配置项、协议与 GUI 设计

### 5.1 OptionID 定义（`src/lib/deskflow/OptionTypes.h`）

新增 4 字节 OptionCode（需确认不与现有码冲突）：

```cpp
// Existing:
// kOptionComputerSwitchDelay   = OPTION_CODE("SSWT");
// kOptionComputerSwitchTwoTap  = OPTION_CODE("SSTT");
static const OptionID kOptionComputerSwitchOnEdgeClick = OPTION_CODE("SSEC");
```

> 说明：该选项仅由 Server 本身消费（在 `Server::processOptions()` 中读取），不改变网络协议，**兼容所有旧版 Deskflow / Barrier / Synergy 客户端**。

### 5.2 Settings 持久化（`src/lib/common/Settings.h` & `Settings.cpp`）

* 在 `Settings::Server` 中新增键：
  ```cpp
  inline static const auto SwitchOnEdgeClick = QStringLiteral("server/switchOnEdgeClick");
  ```
* 将 `Server::SwitchOnEdgeClick` 注册到：
  * `Settings::m_validKeys`
  * `Settings::m_defaultFalseValues`（默认关闭）
* 在 `Config::readSectionOptions()`（`src/lib/server/Config.cpp`）中注入选项：
  ```cpp
  addOption(
      "", kOptionComputerSwitchOnEdgeClick,
      Settings::value(Settings::Server::SwitchOnEdgeClick).toBool()
  );
  ```

### 5.3 GUI 设置界面（`ServerConfigDialog.ui` / `.h` / `.cpp`）

* 位置：`Server Configuration -> Advanced -> Switching` (`groupSwitch`)。
* 新增复选框：`cbSwitchOnEdgeClick`
  * 文案：`Snap to server edge and click (left/right) to switch to client`（中文翻译：`吸附到服务端屏幕边缘并点击左/右键切换至客户端`）
  * 提示（Tooltip）：说明开启后，从服务端切往客户端需在屏幕边缘点击鼠标左键或右键；从客户端返回服务端仍自动切换。
* 同步接入 `ServerConfigDialog` 的 `load`、`save`、`reset`、`isModified`、`isDefault` 逻辑。

---

## 6. 边界条件与风险清单

| 编号 | 风险 / 边界场景 | 应对策略 |
| :--- | :--- | :--- |
| 1 | **按住鼠标左键拖动窗口到边缘** | `isSwitchOkay()` 先校验 `isLockedToComputer()`（含 `isAnyMouseButtonDown()`），拖拽中不会进入 `Armed` 状态；已在 `Armed` 状态时不会受非边缘点击影响。 |
| 2 | **贴边想操作本机滚动条 / 关闭按钮** | 1) 配合现有 `SwitchCorners` 死角保护右上角关闭按钮；<br>2) 若点击被吞影响滚动条操作，后续可增加“抵边外推缓冲阈值”（例如贴边后需再向外推 `>= 8px` 才进入吸附态，普通移到滚动条停住不吸附）。 |
| 3 | **切屏后 Client 收到孤立 `ButtonUp`** | 通过 `m_swallowButtonUp` 精准吞掉触发切换的那次按键对应的 `onMouseUp()`。 |
| 4 | **Windows 钩子线程与主线程的异步竞态** | 钩子拦截点击时，同时判断 `g_edgeClickArmed` **且** 当前物理坐标仍在有效边缘 Jump Zone 内，避免移开边缘后的第一次点击被误吞。 |
| 5 | **吸附期间 Client 断连 / 配置重载 / 分辨率变化** | `handleClientDisconnected()`、`forceLeaveClient()`、`setConfig()`、`handleShapeChanged()`、`onScreensaver(true)` 中统一调用 `clearEdgeClickState()`。 |
| 6 | **多显示器拼接的 Server（凹角 / 非矩形桌面）** | 复用现有 `mapToNeighbor()` 与 `getShape()` 逻辑；Wayland 复用 `PortalInputCapture` 已有的多显示器 barrier 坐标映射。 |
| 7 | **与 `InputFilter` 鼠标快捷键冲突** | `Server` 订阅的是 `InputFilter` 转发后的 `PrimaryComputerButtonDown/Up`。若用户配置了鼠标键宏，可保持 `InputFilter` 优先，或在文档中说明。 |

---

## 7. 分阶段实施路线图

### Phase 1：核心状态机 + 配置 + GUI（跨平台基础可用）
1. 在 `OptionTypes.h`、`Settings.h/cpp`、`Config.cpp`、`ServerConfigDialog.*` 接入 `SwitchOnEdgeClick` 选项。
2. 在 `Server.h/cpp` 实现边缘吸附状态机（`onMouseMovePrimary` / `isSwitchOkay` / `onMouseDown` / `onMouseUp` / 清理钩子）。
3. 编写 `ServerTests` 单元测试覆盖核心状态流转。

### Phase 2：平台层点击拦截与原生吸附体验
1. **Windows**：`MSWindowsHook` + `MSWindowsComputer` 实现 `setEdgeClickArmed`，吸附态吞掉边缘左/右键点击。
2. **macOS**：`OSXComputer` 在 `handleCGInputEvent` 中实现吸附态拦截左/右键点击。
3. **Linux Wayland**：`EiComputer` + `PortalInputCapture` 在吸附态保持 barrier 捕获，支持点击切换与反向回拉超过阈值自动释放。
4. **Linux X11**：补齐 `XI_RawButtonPress/Release` 或边缘 `InputOnly` 拦截窗口。

### Phase 3：手感打磨与视觉反馈（可选）
1. 增加可选参数：外推进入吸附的缓冲距离（避免轻触滚动条误吸附）与回拉脱离阈值（磁吸阻尼）。
2. 通过 Core IPC 向 GUI 发送吸附状态事件，在 Server 屏幕对应边缘渲染极细的半透明高亮指示条（并显示目标 Client 名称）。

---

## 8. 测试验证计划

### 8.1 单元测试（`src/unittests/server/ServerTests.cpp`）
* 未开启 `SwitchOnEdgeClick` 时，行为与原版完全一致。
* 开启后，光标移入 Server 有邻居的一侧 Jump Zone：不切屏，进入 `Armed` 状态。
* `Armed` 状态下收到 `kButtonLeft` 或 `kButtonRight` 按下：切屏至目标 Client，且配对的 `ButtonUp` 被吞掉不转发给 Client。
* `Armed` 状态下收到中键（`kButtonMiddle`）或其他侧键：不触发切屏。
* `Armed` 状态下移离边缘：退出 `Armed`，之后在屏幕内点击左/右键不触发切屏。
* 按住左键拖拽到边缘：因 `isLockedToComputer()` 为 `true`，不进入 `Armed` 也不切屏。
* Client → Server 方向：即使开启本选项，光标滑到 Client 边缘仍自动切回 Server。
* 吸附期间目标 Client 断连：安全清理状态，后续点击不崩溃。

### 8.2 手工验收场景
* Windows / macOS / Wayland / X11 作为 Server 分别连接另一台 Client。
* 贴边左键切屏、贴边右键切屏：确认切换流畅，且 Server 端边缘窗口**未弹出右键菜单、未误点滚动条**，Client 端**未收到多余点击**。
* 从 Client 滑回 Server：确认自动滑回无卡顿。
* 在 Server 端拖拽最大化窗口到边缘：确认不误切。
* 在 Server 端右上角关闭按钮（开启死角）：确认可正常关闭窗口不切屏。

---

## 9. v1 落地详细设计（Windows Server + macOS Client 专版）

针对当前实际部署形态（**Windows 作为 Server，macOS 作为 Client**），v1 聚焦打通 **Server 核心状态机 + 配置/GUI + Windows 钩子拦截闭环 + 单元测试**（同时预留 macOS Server 的 `OSXComputer` 拦截支持）：

### 9.1 为什么 macOS Client 无需任何修改
* Edge-Click Switch 的全部决策、吸附态管理、点击拦截和配对 `ButtonUp` 吞并都在 **Server 侧**完成。
* 触发切屏后，Server 仍发送标准的 `kMsgCEnter` / `kMsgDMouseMove` 等消息，网络协议零变更，**现有 macOS 客户端可直接配合使用**；且从 macOS 滑回 Windows 时沿用 `onMouseMoveSecondary()` 原逻辑，自动平滑切回。

### 9.2 平台层桥接接口（`IPrimaryComputer` / `Computer` / `PrimaryClient`）
在 `IPrimaryComputer` 中新增两个带默认空实现的虚方法（不破坏其他平台编译）：

```cpp
// 通知平台层是否启用了“边缘点击切屏”模式
virtual void setSwitchOnEdgeClick(bool enabled) {}

// 通知平台层当前是否处于吸附态、吸附的边缘方向掩码（DirectionMask）及脱离容差像素
virtual void setEdgeClickArmed(bool armed, uint32_t armedSides = 0, int32_t detachThreshold = 1) {}
```

调用链路：`Server` -> `PrimaryClient` -> `deskflow::Computer` -> `IPlatformComputer`（`MSWindowsComputer` / `OSXComputer`）。

### 9.3 关键细节与 Windows 实机避坑设计

1. **解决 `WM_MOUSEMOVE` 被吞导致光标无法贴边滑动的问题**：
   * 原版 `MSWindowsHook::mouseHookHandler()` 在 `kHOOK_WATCH_JUMP_ZONE` 模式下，当鼠标进入 1px Jump Zone 且 `!bogus` 时返回 `true`（吃掉 `WM_MOUSEMOVE`）。在原版自动切屏模式下无感知，但在边缘点击模式下会导致系统光标停在距边缘 1px 处，既无法沿边缘平滑移动，又会导致点击坐标落在 Jump Zone 外。
   * **v1 方案**：通过 `setSwitchOnEdgeClick(true)` 同步到 `MSWindowsHook` 的原子标志 `g_switchOnEdgeClick`。当该标志为 `true` 时，`WM_MOUSEMOVE` 始终上报 `DESKFLOW_MSG_MOUSE_MOVE` 并返回 `false`，让光标自然停靠并可沿屏幕边缘顺滑移动。
2. **脱离容差（`kEdgeClickDetachThreshold = 4px`）与防手抖**：
   * **进入吸附**：光标进入标准 Jump Zone（Windows 上为 `1px`，如右侧 `x == width - 1`）且目标方向有已连接 Client、未在死角、未锁屏、未按住鼠标按键。
   * **保持/脱离吸附**：进入吸附后允许最多 `3px` 反向微抖（避免点击瞬间手抖 1~2px 误触本机滚动条）；一旦光标背离吸附边缘达到 `>= 4px`（`noSwitch` 检测），立即解除吸附并通知钩子放行点击。
3. **双线程竞态消除（钩子线程 vs 主线程）**：
   * `MSWindowsHook` 使用 `std::atomic` 维护 `g_edgeClickArmed`、`g_edgeClickArmedSides`、`g_edgeClickDetachThreshold`。
   * 仅当 `g_mode == kHOOK_WATCH_JUMP_ZONE`、收到左键/右键按下、`g_edgeClickArmed == true` **且** 当前点击物理坐标仍在 `g_edgeClickArmedSides` 的 `detachThreshold` 范围内时，钩子才返回 `true` 吞掉事件并记录 `g_swallowedEdgeButtons` 掩码。
   * 即使主线程尚未消费最新的移离边缘消息，只要点击发生时物理坐标已离开边缘（`>= 4px`），钩子不会误吞点击；且由于 `WM_MOUSEMOVE` 先于 `WM_LBUTTONDOWN` 入队，主线程亦会先解除吸附再处理点击，双线程行为严格一致。
4. **配对 `ButtonUp` 双保险（防止 Client 收到孤立抬起或 Windows 按钮状态卡死）**：
   * **钩子侧**：若按下被边缘吸附吞掉，记录 `g_swallowedEdgeButtons`；若抬起发生在 `g_mode` 切换为 `kHOOK_RELAY_EVENTS` 之前，钩子也会将其吞掉（不穿透给 Windows 应用），但依然上报 `DESKFLOW_MSG_MOUSE_BUTTON` 以同步状态。
   * **`MSWindowsComputer::warpCursor()` 侧**：切屏触发 `leave()` 时 `warpCursor()` 会清空排队中的输入消息。若极快点击导致配对的 `DESKFLOW_MSG_MOUSE_BUTTON(UP)` 在 `PeekMessage` 循环中被冲掉，我们在清空循环中顺带更新 `m_buttons[button]`，防止 `isAnyMouseButtonDown()` 永久误报“左键仍被按下”。
   * **`Server` 侧**：按下即切屏并记录 `m_swallowButtonUp = id`；后续 `onMouseUp(id)` 匹配时吞掉并清零；若因 `warpCursor` 丢弃导致该 `Up` 未到达，则下一次 `onMouseDown(id)`、切回 `m_primaryClient` 或 `forceLeaveClient()` 会自动清零 `m_swallowButtonUp`，绝不会误吞 macOS 上的下一次正常点击。
5. **屏幕角落双轴判定保护**：
   * 当光标位于角落（如右上角同时命中 `Right` 与 `Top`），若 `Right` 有邻居而 `Top` 无邻居，在 `onMouseMovePrimary()` 中遇到首个可吸附方向即锁定并跳出循环，避免第二方向“无邻居”把刚建立的吸附态清空；若命中死角（`SwitchCorners`）则统一拒绝吸附并清空状态。

