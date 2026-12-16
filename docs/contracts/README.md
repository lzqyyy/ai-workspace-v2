# 冻结契约索引

版本：`OpenAPI 1.19.0 / Proto 1.5.0 / SSE V1.3.0`。房间邀请、插件、Agent 工具和房间角色见 [ADR-0008](../adr/ADR-0008-room-workspace.md)。账号、限流和审计链见 [ADR-0003](../adr/ADR-0003-auth-and-secrets.md)。原冻结日期：2026-11-10；工程包 A 增量冻结：2026-11-16；Run 归属与发送幂等合同收紧：2026-11-19；Conversation 实时通知：2026-11-20；Project 归档与审计读取：2026-11-21；D-13 执行归属与不可信输入边界：2026-11-25；Run Owner / retry target 接口可追溯：2026-11-26；REST 1.14.0-1.16.0 与 SSE V1.2.0 契约索引对齐：2026-12-06。

| 契约 | 文件 | 校验 |
|---|---|---|
| REST | `api/openapi.yaml` | `python tests/validate_contracts.py`；版本须与本文索引一致 |
| Project-first REST | `api/openapi.yaml` | Project/成员/Agent/Conversation 路径与 schema、`client_request_id` 与 `target_agent_id` 必填、角色与房间资源枚举 |
| gRPC | `proto/workspace.proto` | `protoc --descriptor_set_out` + Go/C++ stub generation；版本须与本文索引一致 |
| SSE | `docs/contracts/sse-events.md` | Run SSE 与 Conversation SSE 事件均须在本文档定义；版本须与本文索引一致 |
| 错误码 | `docs/contracts/error-codes.md` | 契约测试校验 OpenAPI 枚举与文档一致 |
| Project 权限/分阶段迁移 | `docs/adr/ADR-0004-project-membership.md` | 文档审查 |
| Run 归属/幂等/并发 | `docs/adr/ADR-0005-run-attribution-idempotency.md` | 文档审查 |
| Conversation 实时通知 | `docs/adr/ADR-0006-conversation-event-stream.md` | 文档审查与专项 E2E |
| 账号、限流与审计链 | `docs/adr/ADR-0003-auth-and-secrets.md` | 文档审查与安全回归 |
| 房间工作区、插件与角色 | `docs/adr/ADR-0008-room-workspace.md` | 文档审查与专项 E2E |

工程包 A 冻结 Project-first 契约；Package B/C 已实现 Project/成员/Agent 与共享 Conversation 路由，并将 Conversation/Message/Run/SSE 权限切换为 Project membership。`1.0.1` 额外收紧发送 `client_request_id` 为必填，并通过 `008` 增加 `runs.initiated_by_user_id`；`1.1.0` 通过 `009` 增加 Conversation `run.available` 事件与回放游标；`1.2.0` 增加 owner-only Project 软归档和脱敏审计读取，并为 `CheckPermissionRequest` 增加显式 `project_id`；`1.3.0` 在 Run 响应中返回推导的 `agent_owner_id`，并在发送/重试响应中返回真实 `target_agent_id`，Proto `1.3.0` 同时为 `GetExecutionContextResponse` 增加 `project_id`、`agent_owner_id`、`initiated_by_user_id`；`1.4.0` 为消息历史增加默认 100/最大 200 的游标分页，并保持 Run SSE envelope 不变。

`1.5.0` 至 `1.13.0` 依次扩展房间工作区、审计与限流、插件清单和成员授权、邀请码、独立 Run 与消息查阅工具；均为兼容增量，细节见 ADR-0003、ADR-0005 和 ADR-0008。Proto `1.4.0` 增加房间 Agent 文档工具，Proto `1.5.0` 增加消息查阅和独立 Run 执行上下文；SSE `V1.1.0` 增加 Conversation `run.available`，Run SSE envelope 保持 `1.0`。

- `1.14.0`（兼容）：插件清单可声明 `agent_tool: true`，已注册只读处理器可经既有 `CallRoomTool` 以 `plugin.<id>` 委托给 Agent；不新增 RPC、端口或数据库迁移语义。
- `1.15.0`（兼容）：Conversation SSE 增加 `room.workspace.changed`，文档、提案、房间邀请等快照变化复用原事件表、游标和授权边界。
- 1.18.0 [候选匹配](../adr/ADR-0010-candidate-matching.md)，项目直接添加成员增加 P6 限制。
- 1.17.0（兼容）：[项目发起](../adr/ADR-0009-project-intake.md) 支持可选创建资料、成员详情和 owner 更新。
- `1.16.0`（兼容）：增加 `/chat` 顺序 Agent 点名、网页首次开户与 Project 账号邀请、房间角色/资源授权和部署插件隔离运行；Conversation SSE 增加 `chat.message.created`。原 `/messages`、Run 状态机、单 active Run 与既有 Worker RPC 继续有效。
- `SSE V1.2.0`（兼容）：在 V1.1.0 上累计新增 `room.workspace.changed` 和 `chat.message.created`；Conversation envelope 的 `schema_version` 仍为 `1.0`，游标、心跳、回放和 Run SSE envelope 不变。

URL 端口、Run 状态机和数据库既有语义保持不变。契约变更遵循 `AGENTS.md` 第 8 节。

- REST 1.19.0 / SSE V1.3.0 [候选沟通](../adr/ADR-0011-candidate-contacts.md) 增加授权快照、结束、分页和账号刷新通知。
