# 核心数据字典 V1.2.0

| 表 | 关键字段 | 说明 |
|---|---|---|
| users | id, username, password_hash, status | 用户；密码仅存 PBKDF2 哈希 |
| sessions | token_hash, expires_at, revoked_at | 会话令牌仅存 SHA-256 摘要 |
| model_providers | provider_type, base_url, model_name, secret_ref | API Key 仅存外部 secret_ref 名称 |
| agents | owner_id, system_prompt, model_provider_id | Agent 身份、所有权与模型配置；加入 Project 不改变 owner_id |
| projects | id, name, description, status, created_by_user_id | 最小 Project；状态 `active / archived`，归档为单向软关闭，本版不做硬删除或取消归档 |
| projects | goal, deliverables, deadline, existing_capabilities, constraints, intake_revision | 发起资料，截止日期为 DATE，缺项为 NULL。修订号从 1 开始，只有活动项目 owner 可修改。 |
| project_members | project_id, user_id, role, added_by_user_id | Project 成员；角色 `owner / editor / viewer`，主键 `(project_id, user_id)` |
| project_agents | project_id, agent_id, added_by_user_id | Project 可用 Agent 映射；不转让 Agent 所有权，历史 Message/Run 在移除后保留 |
| conversations | owner_id, agent_id, project_id, visibility, review_reminder_* | `owner_id` 为创建者；`agent_id` 为历史默认 Agent；基础权限归属为 Project membership，`visibility` 与邀请/资源授权共同决定房间访问 |
| messages | conversation_id, sender_id, seq, content, run_id, client_request_id, chat_mentions, review_proposal_id | 用户消息与最终 Agent 消息；只追加，不编辑、不删除 |
| runs | conversation_id, agent_id, trigger_message_id, initiated_by_user_id, standalone_prompt, context_end_seq, standalone_request_id, status | `agent_id` 等于发送请求的 `target_agent_id`；`initiated_by_user_id` 为实际发起/重试者；独立 Run 可不含触发消息；一个 Conversation 最多一个 active Run |
| retry_idempotency | user_id, operation, key, run_id, source_run_id | Retry Idempotency-Key 与首次创建 Run 的映射 |
| jobs | run_id, lease_token, lease_until, attempt_count | PostgreSQL 租约队列 |
| run_events | run_id, seq, event_type, payload_jsonb | Run SSE 回放事实源 |
| conversation_events | conversation_id, seq, event_type, payload_jsonb | Conversation 级 `run.available`、`room.workspace.changed`、`chat.message.created` 回放事实源；由 C++ 唯一写入 |
| audit_events | action, resource, result, request_id, chain_seq, chain_hash | 不含消息正文和密钥；链式审计记录 Project/房间/Agent/权限/运行操作；owner 读取接口仅返回白名单字段 |

## 关键约束

- `messages.client_request_id` 唯一索引为 `(conversation_id, sender_id, client_request_id)`，仅约束用户消息且三者均非空。
- `conversations.project_id` 由 `006` 回填并建索引，由 `007` 收紧为 `NOT NULL`；兼容 C++ 创建路径会先确保 legacy Project、owner 成员和 Project Agent 映射存在。Package C 已完成 Project-first Conversation、消息/SSE 权限和单 active Run 事务。
- `client_request_id` 和 `target_agent_id` 都是 REST 发送消息请求的必填字段；前者按 sender 范围做幂等，后者映射到 `runs.agent_id`。
- `runs.initiated_by_user_id` 由 `008_run_initiated_by.sql` 新增并回填；发送时等于当前发送者，retry 时等于当前重试者。
- `conversation_events` 由 `009_conversation_events.sql` 新增，`(conversation_id, seq)` 唯一；事件在对应 Run、聊天或房间业务事务内由 Core 写入，不在 Worker 业务代码中生成。
- Run 的“自己的 Run”权限按 `runs.initiated_by_user_id` 判断，而不是按 `trigger_message_id` 的消息作者推断。
- 不建立独立的 `conversation_members` 成员资格表；Project 成员资格是基础边界，`visibility=project` 对全部成员可见，`visibility=invited` 另需邀请或 `room.read` 授权。
- Agent owner 必须是 Project member；只有 owner 自己能把自己的 Agent 加入 Project。
- 一个 Conversation 同时最多一个 `queued/running` Run；由 Project + Conversation 行锁、active Run 检查、409 返回和 partial unique index 共同保证。
- 房间写入与文档审阅同时受 Project 角色上限、房间角色、资源授权和 Project active 状态约束；前端状态不参与授权。
# MVP 2.0 能力缺口表

## capability_gaps

保存一份当前可编辑草稿。`draft_revision` 用于乐观锁；`confirmed_version` 和 `confirmed_draft_revision` 指向最近一次确认状态。草稿内容与确认快照分离。

## capability_gap_versions

保存不可变确认快照，主键为 `(gap_id, version)`。后续匹配结果引用该键，候选沟通另存实际授权展示快照。T2 草稿修订历史不在本表保存。

## 封闭候选池、匹配与定向联系（027–028）

| 表 | 关键字段 | 说明 |
|---|---|---|
| candidate_pool_grants | project_id, pool | 运营逐项目授权，撤销后失效，不转移至其他项目 |
| candidate_profiles | id, pool, user_id, kind, agent_id, tag, verification, verification_source, evidence, hours, terms, mode, status, share_school, share_city, revision | 受邀责任账号。核验来源不对外。证据为空表示缺失，可用时间为空表示待确认。状态 invited / published / withdrawn / disabled |
| candidate_matches | project_id, owner_id, gap_id, version, pool, filters, rule_version, created_at, client_request_id, revoked | 发起人私有的规则查询，授权被收回或发起人失权时不可恢复 |
| candidate_results | match_id, profile_id, revision, position, reasons, shown | 候选修订、理由与排名。已返回的真人和 Agent 联系人受 P6 约束，撤回不清除限制 |
| candidate_contacts | match_id, profile_id, brief, capability, gap_snapshot, closed, ended, exited, read_until | 将确认版本中勾选的字段保存在 gap_snapshot，旧记录为空对象。ended 表示一方主动结束沟通，closed 禁止回复，exited 撤销阅读，read_until 到期停止访问 |
| candidate_inbox_revisions | user_id, revision | 每账号一行。同一事务中按账号顺序更新并通知，断线期间多次变化合并为一次重新读取 |
| candidate_notes | contact_id, seq, sender_id, client_request_id, body | 按双方和请求标识去重，与共享消息、Run 及上下文隔离 |

`eligible_candidates` 校验发布、账号、Agent 归属和状态。`candidate_threads` 检查当前项目角色、池授权、退出、阅读期限与只读条件。两个视图仅供 Core 使用。

## 房间、插件、账号与限流扩展表

| 表 | 关键字段 | 说明 |
|---|---|---|
| conversation_invitations | conversation_id, project_id, user_id, accepted | 私密房间邀请；Project 成员移除时级联删除 |
| conversation_document_versions | conversation_id, version, content, author_id | 房间共享文档不可变版本 |
| conversation_proposals | id, conversation_id, base_version, content, status, agent_* | 人工或 Agent 变更提案；接受时校验基准版本 |
| project_room_plugins | project_id, plugin_id, enabled, handler | Project 级插件安装、启停和处理器绑定 |
| conversation_plugin_grants | conversation_id, project_id, plugin_id | 旧房间级插件授权，迁移后仅保留兼容记录 |
| conversation_doc_stats_grants | conversation_id, project_id, user_id | 旧文档统计成员授权，018 迁移到统一成员插件授权 |
| conversation_agent_tool_grants | conversation_id, project_id, agent_id, scope, expires_at | Agent Owner 对房间文档、消息和已注册插件的委托 |
| conversation_member_plugin_grants | conversation_id, project_id, plugin_id, user_id | 房间管理者对具体成员的插件授权 |
| request_rate_limits | scope_key, minute, hits | Core 实例共享的登录/写入/SSE 限流计数 |
| audit_chain_head | singleton, seq, hash | 全局审计链头；插入审计事件时由触发器原子更新 |
| conversation_invitation_codes | conversation_id, project_id, user_id, code_hash, expires_at | 房间一次性邀请码，仅保存摘要 |
| conversation_chat_targets | conversation_id, message_id, position, agent_id, request_id, run_id, skipped | `/chat` 顺序点名队列；最多 8 个目标 |
| web_account_bootstrap | singleton, completed_at | 首次网页开户是否仍可用 |
| project_account_invitations | id, project_id, username, role, issuer_id, code_hash, expires_at | Project Owner 签发的账号+成员资格邀请 |
| conversation_member_roles | conversation_id, project_id, user_id, role | 房间角色覆盖；仍受 Project membership 与房间访问资格约束 |
| conversation_resource_grants | conversation_id, project_id, user_id, scope | `room.read` / `doc.write` / `doc.review` 资源授权 |
