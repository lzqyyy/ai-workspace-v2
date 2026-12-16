# 数据库 ER 设计 V1.2.0

- 数据库：PostgreSQL 16+
- 迁移：`db/migrations/001_init.sql` 至 `028_candidate_contacts.sql`
- 唯一业务写入者：C++ Core
- Worker 禁止连接 PostgreSQL

## 1. ER 图

```mermaid
erDiagram
    users ||--o{ projects : creates
    users ||--o{ project_members : joins
    projects ||--o{ project_members : contains
    projects ||--o{ project_agents : exposes
    agents ||--o{ project_agents : available_in
    users ||--o{ agents : owns
    users ||--o{ conversations : creates
    projects ||--o{ conversations : groups
    projects ||--o{ capability_gaps : identifies
    capability_gaps ||--o{ capability_gap_versions : confirms
    projects ||--o{ candidate_pool_grants : authorizes
    users ||--o{ candidate_profiles : controls
    agents o|--o{ candidate_profiles : represents
    capability_gap_versions ||--o{ candidate_matches : scopes
    projects ||--o{ candidate_matches : owns
    users ||--o{ candidate_matches : initiates
    candidate_matches ||--o{ candidate_results : ranks
    candidate_profiles ||--o{ candidate_results : qualifies
    candidate_results ||--o| candidate_contacts : opens
    candidate_contacts ||--o{ candidate_notes : contains
    users ||--o| candidate_inbox_revisions : receives
    users ||--o{ capability_gaps : edits
    users ||--o{ capability_gap_versions : confirms
    users ||--o{ sessions : authenticates
    model_providers ||--o{ agents : configures
    agents ||--o{ conversations : historical_default
    conversations ||--o{ messages : contains
    conversations ||--o{ runs : executes
    conversations ||--o{ conversation_events : notifies
    agents ||--o{ runs : serves
    model_providers ||--o{ runs : selected_for
    messages ||--o| runs : triggers
    runs ||--|| jobs : leases
    runs ||--o{ run_events : streams
    projects ||--o{ conversation_invitations : grants_room_access
    conversations ||--o{ conversation_invitations : invites
    conversations ||--o{ conversation_document_versions : versions
    conversations ||--o{ conversation_proposals : proposes
    conversations ||--o{ conversation_chat_targets : queues
    messages ||--o{ conversation_chat_targets : mentions
    projects ||--o{ project_room_plugins : enables
    conversations ||--o{ conversation_member_roles : assigns
    conversations ||--o{ conversation_resource_grants : grants
    runs ||--o| messages : produces
    users ||--o{ audit_events : acts
    users ||--o{ runs : initiates
    users ||--o{ retry_idempotency : owns
    runs ||--o{ retry_idempotency : retried_as
```

## 2. 不变量

- Project 成员是 Conversation、Message、Run 和 SSE 的基础访问边界。`visibility=project` 的房间对全部 Project 成员可见；`visibility=invited` 的房间还要求创建者、已接受邀请或 `room.read` 资源授权。不建立独立的 `conversation_members` 成员资格表；`conversation_member_roles` 只保存房间内角色覆盖。
- `conversations.owner_id` 保留为创建者字段，不再作为权限归属；`conversations.agent_id` 保留为历史默认 Agent 字段。
- 新消息请求必须携带 `client_request_id` 和 `target_agent_id`；目标 Agent 写入 `runs.agent_id`，`target_agent_id` 不是 `messages` 表字段。
- 一个 Conversation 同时最多一个 `status IN ('queued','running')` 的 Run；由 Project + Conversation 行锁、409 返回和 `ux_runs_one_active_per_conversation` partial unique index 共同保证。
- Message 历史按 `after_seq` 游标分页，默认 100、最大 200；RunEvent 单次增量查询最多 200 条。
- `messages.client_request_id` 按 `(conversation_id, sender_id, client_request_id)` 唯一，不同用户可使用相同客户端请求 ID；同一用户重复请求返回原消息和 Run。
- `runs.initiated_by_user_id` 表示实际发起或重试该 Run 的用户；`trigger_message_id` 保留不可变的原始触发消息。独立 Run 使用 `standalone_prompt`、`context_end_seq` 与 `standalone_request_id`，此时 `trigger_message_id` 为空。
- Project 内一个用户只有一个角色；至少一个 `owner` 由应用事务保证。不能移除或降级最后一个 owner。
- Project owner 独占能力缺口写入与确认；成员可读。当前草稿使用 `draft_revision` 乐观锁，确认版本以 `(gap_id, version)` 保持不可变引用。
- Agent 继续由 `agents.owner_id` 拥有；加入 Project 不转让所有权。Agent owner 必须是 Project 成员，且只有 owner 自己能执行加入操作。
- `/messages` 在一个事务中创建用户消息、Run 和 Job；`/chat` 保存一条聊天消息并顺序登记最多 8 个点名目标，由后续 Run/Job 逐步领取。独立 Run 可为同一次执行保存 standalone prompt 而不创建用户消息。
- 每个 Run 恰好一个 Job；重试创建新 Run，不复用旧 Job。
- 每个 Run 最多一条 assistant 最终消息，由 `ux_messages_assistant_run` 保证。
- Retry Idempotency-Key 在用户范围内唯一；重复 key 返回首次创建的 Run。
- `(run_id, seq)` 唯一；终态事件按 `run_id + event_type` 唯一。
- `(conversation_id, seq)` 唯一；`conversation_events` 记录 `run.available`、`room.workspace.changed` 和 `chat.message.created`，全部由 C++ 在对应业务事务内写入。
- 消息只追加；正文不进入审计，`audit_events.metadata_jsonb` 禁止放正文和密钥。

## 3. 分阶段迁移边界

`006_multiplayer_foundation.sql` 完成增量数据冻结与回填：

- 为已有 Agent/Conversation owner 创建确定性 legacy Project；
- 写入 owner 成员关系与 Project Agent 映射；
- 回填 `conversations.project_id`。

工程包 C 的 `007_conversation_project_required.sql` 在兼容 Conversation 写入已切换为始终提供 `project_id` 后，将 `conversations.project_id` 收紧为 `NOT NULL`。`008_run_initiated_by.sql` 新增并回填 `runs.initiated_by_user_id`；`009_conversation_events.sql` 新增 Conversation 级可回放事件表；`010_single_active_run.sql` 增加单 active Run 唯一索引；`011_capability_gap_versions.sql` 新增当前缺口草稿和不可变确认版本。Package B/C 已完成 Project-first Conversation 路由、Project membership 运行权限，以及基于 Project + Conversation 行锁的单 active Run 事务。迁移不得删除现有数据，也不得修改既有迁移。

`012_room_workspace.sql` 增加会话可见性和邀请。邀请的 Project 成员外键在成员移除时级联删除。文档版本、变更提案和插件授权按会话关联，项目插件的启停状态按 Project 关联。

`013_member_doc_stats_grants.sql` 增加成员级文档统计授权。`014_event_notifications.sql` 为 Run/Conversation 事件增加 PostgreSQL 通知触发器。`015_request_limits_audit_chain.sql` 增加共享限流表、审计链头和链校验触发器。`016_room_digest_and_proactive.sql` 增加房间速览/提醒设置。`017_room_agent_tools.sql` 增加房间 Agent 工具委托和提案来源。`018_member_room_plugin_grants.sql` 改为按成员授权插件。`019_audit_chain_diagnostics.sql` 增加审计链诊断函数。`020_room_invitation_codes.sql` 增加一次性房间邀请码。`021_room_tools_standalone_runs.sql` 增加消息查阅工具和独立 Run 字段。`022_agent_room_plugins.sql` 扩展 Agent 插件委托范围。`023_room_chat.sql` 增加聊天点名队列。`024_web_account_invitations.sql` 增加首次网页开户和账号邀请。`025_room_member_permissions.sql` 增加房间角色与资源授权。026 扩展 projects 发起字段和修订号，不改变关联。

001-010 为 `main` 既有迁移，本次候选未修改；011-028 均为只增迁移。013 与 018 会删除被新授权模型取代的旧授权行，但不会删除用户、消息、文档、Run 或审计事实。027 建立独立候选档案、匹配和联系关系，不创建项目成员。028 增加授权字段快照、主动结束标记、阅读截止时间与收件箱修订号。

## 4. 权限查询约束

| 对象 | 目标授权条件 |
|---|---|
| Project | `project_members.user_id = current_user_id` |
| Project Member/Agent 列表 | 当前用户是 Project member |
| Capability Gap | Project member 可读；只有 active Project 的 owner 可创建、更新、确认 |
| 候选沟通 | 当前账号为 `candidate_threads` 的发起人或责任人，回复另需非只读。账号 SSE 只返回自己的收件箱修订提示 |
| Conversation | 当前用户是所属 Project member，且房间为 Project 可见、本人为创建者/受邀者，或持有 `room.read` 授权 |
| Message | 所属 Conversation 的 Project 对当前用户可见 |
| Agent 使用 | Agent 在 `project_agents` 中且 active；发送者为 owner/editor、对当前房间有访问权，并满足房间非 viewer 角色 |
| 房间文档/审阅 | Project 成员资格 + 房间访问资格；写入另需非 viewer 角色或 `doc.write`/`doc.review` 资源授权 |
| 插件与 Agent 工具 | Project owner 配置插件；房间管理者授权成员；Agent owner 授权工具，执行时复核当前租约、房间、安装/启停与双方权限 |
| Project/房间归档状态 | Project 归档后读取保留；所有状态变更 action 由 Project active 门禁拒绝 |
| Run / SSE / Conversation events | 所属 Conversation 的 Project 对当前用户可见；viewer 只读，非成员 403 |
| Run 取消/重试 | owner/editor 操作 `runs.initiated_by_user_id = current_user_id` 的 Run；owner 可操作任意 Run |
| Job / run_events | 仅内部 Worker 凭短期 lease 访问 |

## 5. 当前实现状态

工程包 B/C 已实现 Project、ProjectMember、ProjectAgent 路由、角色授权、最后 owner 保护、active Run 移除保护和成员移除后的 Agent 映射清理，以及共享 Conversation、必填 `client_request_id`/`target_agent_id` 发送、Conversation/Message/Run/SSE 的 Project 授权和显式 Run 发起者。Project 支持 owner-only 软归档与脱敏审计读取；归档后读取保留、写操作 409。

V0.3.0 候选进一步实现私密房间、邀请码、共享文档与审阅、房间角色/资源授权、插件安装与成员授权、隔离 Python 插件、Agent 房间工具、独立 Run、聊天点名、网页开户/账号邀请、共享限流和审计链诊断。原生前端已接入上述房间协作、审计、账号和插件界面；2.5 秒消息轮询保留为 SSE 兜底。当前候选状态为 PASS / MERGE-READY，尚未合并 `main`。
