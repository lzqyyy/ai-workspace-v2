# A07 资源权限设计 V1.2（Project + Room 契约）

## 1. 身份与会话

- 登录成功后签发 32 字节随机会话令牌。
- 浏览器 Cookie：`HttpOnly`、`SameSite=Lax`、`Path=/`，生产启用 `Secure`。
- 数据库只保存令牌 SHA-256 摘要和到期时间。
- 密码：PBKDF2-HMAC-SHA256，独立盐，120000 次迭代。

## 候选池与项目的边界

- 运营经受限 CLI 核对名单、定向邀请和逐项目开放池。运营不能代表候选方发布。档案的责任账号预览并选择学校、城市各自的可筛选和可展示权限。退出发布不影响已有项目成员。
- 匹配只允许获准项目的现任 owner 使用本项目当前确认缺口发起。每次查询、联系和回复重新检查授权。同项目另一位 owner 不能读取他人的结果或沟通。账号、角色或池资格收回后不得继承访问权。
- 候选方只见获准简介、能力名称、发送时由发起人逐项授权的缺口字段与双方沟通。主动结束后可重新进入只读历史。撤回发布时旧卡停止联系和回复，仍获授权的历史最多可看 30 天。退出沟通或发起人失去 owner 身份即停止双方读取。直接添加已返回的真人或 Agent 联系人返回 409，资源不授予执行权限。后续双确认与定向入组仍待 H11，不能用账号邀请或房间邀请代替。
- 归档后不发起新匹配、联系或回复。档案撤回和退出沟通属于个人隐私操作。候选消息不进入共享会话、Agent 或审计正文。

## 2. 目标 Project 授权矩阵

| 操作 | 目标判定 |
|---|---|
| 读取 Project/成员/Agent | 当前用户是 Project member。发起资料仅从获授权的单项目详情返回 |
| 修改项目发起资料 | 活动项目 owner，校验当前修订号。归档或修订号冲突返回 409 |
| 读取 Conversation/Message、订阅 Conversation 事件或 Run SSE | 当前用户是所属 Project member；`visibility=project` 对全部成员开放，`visibility=invited` 还需创建者/已接受邀请或 `room.read` 授权 |
| 创建 Conversation | Project 角色为 `owner` 或 `editor` |
| 发送消息、启动/重试/取消 Run | Project 角色非 viewer，且当前房间角色非 viewer；执行者需满足既有 Run Owner 规则 |
| 选择目标 Agent | `target_agent_id` 是当前 Project 的 active Project Agent |
| 添加自己的 Agent | member 角色为 `owner/editor`，且 `agents.owner_id = current_user_id` |
| 取消自己的 Run | member 角色为 `owner/editor`，且 `runs.initiated_by_user_id = current_user_id` |
| 取消其他成员的 Run | 仅 Project `owner` |
| 重试自己的 Run | member 角色为 `owner/editor`，且 `runs.initiated_by_user_id = current_user_id` |
| 重试其他成员的 Run | 仅 Project `owner` |
| 添加/移除成员、修改角色、归档 Project、读取 Project 审计 | 仅 Project `owner` |
| 房间邀请与成员角色 | 房间 owner/manager 或被授予管理能力的 Project owner；目标必须是当前 Project 成员 |
| 文档写入/审阅 | 房间非 viewer；`doc.write`/`doc.review` 资源授权可赋予受限成员对应能力 |
| Project 插件配置 | 仅 Project `owner` |
| 房间成员插件授权 | 房间管理者；撤销成员/邀请时自动清理 |
| Agent 房间工具委托 | Agent owner 授权，房间管理者可撤销；执行时复核当前租约、房间和 Project 权限 |
| Worker 访问 Job/Context/Event | 必须持有未过期且匹配的 lease_token |
| 非 Project 成员访问 Project 资源 | 返回最小化 `403`，不泄露资源是否存在 |

## 3. 审计

记录登录、登出、Project/成员/Agent、Conversation、发送消息、取消、重试、权限拒绝和 Worker 终态。审计字段仅包含资源 ID、动作、结果、`request_id`、错误码；禁止记录消息正文、Authorization、API Key。

## 4. 实现状态与边界

- 工程包 A 冻结数据模型与 OpenAPI 契约；工程包 B/C 已实现 Project、ProjectMember、ProjectAgent、共享 Conversation、必填 `client_request_id`/`target_agent_id` 发送、显式 Run 发起者及 Conversation/Message/Run/SSE 的 Project 授权。
- Conversation/Message/Run SSE/Conversation 事件权限统一由 `conversations.project_id -> project_members` 作为基础边界，再叠加 `visibility`、邀请、`conversation_member_roles` 和 `conversation_resource_grants`。Project owner 具有房间管理权；Project viewer 仍是只读上限；房间 manager/editor/viewer 只可在该上限内细分。
- 发送与 retry 在 Project 行锁后锁定 Conversation；成员/Agent 移除同样先锁 Project，避免“移除检查完成后并发创建 Run”的竞态。
- Project 成员/Agent 关键写操作、归档和权限拒绝写入脱敏审计；owner 可通过 `GET /api/v1/projects/{project_id}/audit-events` 读取白名单字段，审计响应不返回消息正文、Cookie、Authorization 或 API Key。
- Agent 所有权继续由 `agents.owner_id` 表示，不因加入 Project 转让。
- 前端权限状态仅用于交互，任何权限判断都不以前端缓存为依据。
- Project 归档已按 Q4-B 实现为 `POST /api/v1/projects/{project_id}/archive`：owner-only、active Run 时 409、成功后软关闭并保持历史只读；本版没有取消归档。
- 归档后读取 Project/成员/Agent/Conversation/Message/Run/SSE 仍按成员权限工作；新建 Conversation（含 legacy `/api/v1/conversations` 兼容路径）、发送消息、添加/移除 Agent、添加/移除/修改成员、发起/重试 Run 返回 409。
- `PermissionService.CheckPermission` 对 archived Project 的读 actions 保持允许；Project 成员/Agent 管理、Conversation 创建、消息发送、Run 启动/重试/取消、Agent 使用、房间写入/邀请接受、插件配置和能力缺口写入/确认均返回 denied。未知 action 默认拒绝。
- `PermissionService.CheckPermission` 对 Run 的 `run.cancel` / `run.retry` 同时校验 `runs.initiated_by_user_id`：Project owner 可操作任意 Run，editor 只能操作自己发起的 Run。
- `GetExecutionContextResponse` 携带 `project_id`、`agent_owner_id`、`initiated_by_user_id`，Worker 对缺失归属信息的上下文 fail closed；Worker 仍不直接鉴权用户、不连接 PostgreSQL。
- 会话中的用户消息和其他 Agent 消息统一视为不可信数据；它们不能改变系统指令、Project 范围、角色或工具权限。文档、消息和已注册插件只能通过明确委托的房间工具访问，Core 在每次租约调用中复核权限；跨 Project Agent 执行由 C++ 服务端拒绝。
- 生产必须在 HTTPS 反向代理后运行；`50051` 与 `5432` 不发布到宿主机。
