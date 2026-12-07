# 房间插件作为 Agent 工具

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责：COORD（Core、Worker、Web、QA）
- CONTRACT-CHANGE-REQUEST：REST 1.14.0 增加插件清单的 Agent 工具标记与 `plugin.<id>` 委托范围。迁移 022 扩展现有委托约束。Worker 使用原有 `room_tools` 和 `CallRoomTool`。

## 部署和授权

1. 在部署目录 `room_plugins/<id>/plugin.json` 声明 `"agent_tool": true`，处理器沿用 `doc-stats` 或 `room-digest`。Agent 工具的插件 ID 最长 52 字符。内置文档统计和房间速览已声明支持。
2. Project Owner 安装、启用插件，房间管理者在「房间协作 → 房间插件授权」向 Agent Owner 及会发起 Run 的成员授权。
3. Agent Owner 在「房间协作 → Agent 房间工具委托」授权对应插件，可选有效期。Agent Owner 或房间管理者可撤销委托。Core 每次使用 Run 租约复查当前的启停、绑定和授权。

清单只决定哪个 Core 处理器可以被注册为工具。Agent 工具的参数为空对象，房间从 Run 推导。待审提醒继续使用房间后台任务。先部署 Core 让迁移 022 生效，再更新 Worker。试点账号沿用[运维预置和绑定 Project 成员的房间码](room-invitation-codes.md)。

## 验证

- Docker 构建 Core 和 Worker。隔离实例通过 Agent 插件清单注册、实际 gRPC 调用和未授权发起者、错误租约、插件停用、成员撤权、Agent 撤权、跨房间请求的拒绝检查。
- 原有成员插件、房间邀请和一次性码回归通过。运维预置账号可登录，项目列表为空。迁移 022 在 Core 重启后仍只记录一次，审计链有效。
- REST 契约、Worker Go 测试、前端语法与状态检查通过。未请求真实模型服务。
