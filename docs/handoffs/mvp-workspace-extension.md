# MVP Workspace 扩展

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责：COORD（Core、Worker、Web、QA）
- CONTRACT-CHANGE-REQUEST：REST 1.16.0 加入兼容的纯聊天和顺序 Agent 点名入口，以及试点账号、房间权限和部署插件的受控扩展。现有 `/messages` 单 Agent 入口、Run 状态机和单活动 Run 约束继续有效。

## 聊天

`POST /api/v1/conversations/{id}/chat` 接收消息和可选 `mentioned_agent_ids`。网页「发送」使用该入口，「点名所选 Agent」可将选择器中的 Agent 加入正文。普通消息允许在活跃 Run 中发送。一次最多点名八个 Agent，房间最多保留 32 个待执行点名。Core 保存一条消息并在项目锁内逐项检查发起者及 Agent Owner 权限后创建 Run。待执行点名不会占用活动 Run 槽位。Worker 领取 Job 时触发下一项，失权项标记 `skipped`。客户端用 `chat.message.created` 读取消息，用 `run.available` 继续订阅 Run SSE。

## 审阅、账号和插件

- [房间成员权限与审阅](mvp-room-roles.md)
- [网页初始化与账号邀请码](web-account-invitations.md)
- [部署 Python 房间插件](deployment-room-plugins.md)

## 数据库

迁移 023 至 025 为增量升级。先停旧 Core，再由新 Core 按数据库迁移版本执行。新 Core 不会重放已应用的旧约束，避免已有插件委托导致 021 重放失败。现有 Worker 契约继续适用。启用插件时启动额外 Compose 服务。开户密钥仅按部署需要设置。房间和账号邀请仍为各自的授权入口。

## 验证

- Docker 构建及 `room_chat.py`、`room_roles.py`、`web_account_invitations.py`、`deployment_room_plugin.py` 实际 HTTP/gRPC 验收通过。
- `room_agent_tools.py`、`room_extensions.py`、前端状态检查、OpenAPI 契约门禁和 Mock Worker 双浏览器 2H+2A 通过。
- 空库执行迁移通过。已经保存插件委托的数据库重启后健康检查通过，迁移 023 至 025 各记录一次，审计链校验通过。
