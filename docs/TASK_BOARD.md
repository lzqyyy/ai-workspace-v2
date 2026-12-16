# 基础对话平台任务看板

更新时间：2026-12-16
当前版本：V0.2.0（RELEASE）
候选版本：V0.3.0 workspace room extension（PASS / MERGE-READY）
发布状态：`v0.2.0` 已合并 `main` 并发布；`v0.3.0` 候选尚未合并、尚未创建 tag，最终代码 head `424f0b1`，GitHub CI 47738684800 PASS

## 当前任务

v0.3.0 收口统一证据：最终代码 head `424f0b1`，GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS；详细验收见 [V0.3.0 验收记录](acceptance/V0.3.0-workspace-room-extension.md)。

| 任务 | 主责 | 状态 | 交付/证据 |
|---|---|---|---|
| M2-H10 候选沟通、状态与恢复 | CORE（协调 COORD、WEB、QA） | REVIEW | [交接](handoffs/M2-H10.md) · M2-T29–31，候选授权、历史、账号通知与弹窗 |
| M2-H07-H08 封闭池与匹配 | CORE（协调契约、WEB、QA） | REVIEW | [交接](handoffs/M2-H07-H08.md) · OpenAPI 1.18.0、迁移 027、候选授权、规则匹配和定向联系。技术回归通过，真实试点待验。 |
| AC2-01 项目发起 | CORE（协调契约、WEB、QA） | REVIEW | [交接](handoffs/AC2-01.md) · M2-T03/05/07/08，api、db、server、frontend、tests 和配套文档 |
| PERM-20261206 CheckPermission 归档 Project 状态门禁 | CORE/QA | DONE | `room.write`、`room.invitation.accept`、`run.start`、`room.plugin.configure` 已纳入 archived 状态门禁；active/archived 对照与默认拒绝断言通过；最终代码 head `424f0b1` 的 GitHub CI 47738684800 PASS；见 [交接](handoffs/PERM-20261206-check-permission-archived-room.md) |
| CI-20261206 专项回归接入 | QA/COORD | DONE | `tests/room_chat.py`、`room_roles.py`、`web_account_invitations.py`、`request_limits.py`、`login_proxy.py`、`room_agent_tools.py`、`room_plugins.py`、`document_review.py`、`event_notifications_guard.py` 已由 `scripts/test-specialty.ps1 -Docker` 串行接入；最终代码 head `424f0b1` 的 GitHub CI 47738684800 PASS |
| DOC-20261206 契约版本与当前事实对齐 | COORD | DONE | OpenAPI 1.16.0 / Proto 1.5.0 / SSE V1.2.0 与代码、事件和迁移索引一致；最终代码 head `424f0b1` 的 GitHub CI 47738684800 PASS；[交接](handoffs/DOC-20261206-contract-version-alignment.md) |
| WORKSPACE-STANDALONE-RUN 房间消息工具与独立 Run | COORD | DONE | 最终代码 head `424f0b1`；GitHub CI 47738684800 PASS；[验收交接](handoffs/room-message-tools-standalone-run.md) |
| WORKSPACE-ROOM-CODES 房间邀请码与试点账号 | COORD | DONE | 最终代码 head `424f0b1`；GitHub CI 47738684800 PASS；[验收交接](handoffs/room-invitation-codes.md) |
| WORKSPACE-PLUGIN-AGENT-TOOLS 房间插件作为 Agent 工具 | COORD | DONE | 最终代码 head `424f0b1`；GitHub CI 47738684800 PASS；[交接](handoffs/room-plugin-agent-tools.md) |
| WORKSPACE-ROOM-COLLABORATION 房间实时协作、审计界面与反代限流 | COORD | DONE | 最终代码 head `424f0b1`；GitHub CI 47738684800 PASS；[交接](handoffs/room-collaboration-followup.md) |
| WORKSPACE-MVP-EXTENSION 聊天点名、房间权限、试点开户和部署插件 | COORD | DONE | 最终代码 head `424f0b1`；GitHub CI 47738684800 PASS；[交接](handoffs/mvp-workspace-extension.md) |
| WORKSPACE-AUDIT-CI 房间审计诊断与 GitHub CI | COORD | DONE | 最终代码 head `424f0b1`；GitHub CI 47738684800 PASS；[验收交接](handoffs/room-audit-ci.md) |
| WORKSPACE-PLUGIN-MEMBER-GRANTS 房间插件清单及成员授权 | COORD | DONE | 最终代码 head `424f0b1`；GitHub CI 47738684800 PASS；[验收交接](handoffs/room-plugin-member-grants.md) |
| WORKSPACE-AGENT-TOOLS 房间 Agent 委托与文档工具 | COORD | DONE | 最终代码 head `424f0b1`；GitHub CI 47738684800 PASS；[验收交接](handoffs/room-agent-tools.md) |
| CLOSEOUT-20261207 v0.3.0 合并就绪审查 | COORD | DONE | 最终代码 head `424f0b1`；GitHub CI 47738684800 PASS；无 P0/P1 阻断项，建议 fast-forward；见 [验收](acceptance/V0.3.0-workspace-room-extension.md) 与 [交接](handoffs/CLOSEOUT-20261207-v030-merge-readiness.md) |
| G00 独立仓与目录骨架 | COORD | DONE | 独立 Git 仓、CMake、目录与 README |
| G01 冻结契约 | COORD | DONE | OpenAPI 3.1、Proto、SSE、错误码、ADR |
| G02 数据库 ER 与迁移 | CORE | DONE | ER 图、只增幂等迁移、空库自动初始化 |
| G03 QA 运行骨架 | QA | DONE | Mock Provider、Compose、运行脚本 |
| G10 C++ 基础 REST | CORE | DONE | 登录、Agent、会话、消息、权限 |
| G11 Run/Job 编排与 SSE | CORE | DONE | 事务创建、租约、事件、回放、取消 |
| G12 C++ gRPC 服务 | CORE | DONE | 7 RPC（含 CheckPermission） |
| G13 Worker 主循环与租约 | WORKER | DONE | Claim、Heartbeat、完成/失败/取消 |
| G14 模型适配器与 Mock | WORKER | DONE | Mock + OpenAI-compatible |
| G15 前端登录与对话 | WEB | DONE | 原生 HTML/CSS/JS 工作台 |
| G16 SSE 与断线回放 | WEB | DONE | EventSource、游标持久化、刷新恢复 |
| G17 权限、审计与敏感信息 | CORE | DONE | 所有者隔离、审计脱敏 |
| G18 超时、取消、重试、幂等 | CORE/WORKER | DONE | 租约回收、双回调幂等 |
| G20 集成与 E2E | QA | DONE | `tests/e2e.py` PASS |
| G21 部署包与 Runbook | QA | DONE | Compose、Dockerfile、A03/A14 |
| G22 发布审查与归档 | COORD | DONE | V0.1 验收记录 |
| H01 Demo 密码策略对齐 | COORD/CORE/WEB | DONE | `004_demo_password`、8 位策略、E2E |
| H02 本地 Origin 允许列表 | COORD/CORE | DONE | localhost/127.0.0.1 允许，其他拒绝 |
| HOTFIX-20261112 Docker Core 构建依赖 | COORD/QA | DONE | 固定 Drogon 1.9.14，Compose 构建/启动/E2E 通过 |
| HOTFIX-20261113 Core 一致性与健康检查 | CORE/WEB/QA | DONE | Lease 校验、retry 幂等、字段类型、会话切换 SSE、health 503；专项与 E2E PASS |
| PHASE2-20261113 阶段二边界与稳定性修补 | CORE/WEB/QA | DONE | 并发 send 幂等、取消优先于 lease 过期、未知字段/长度校验、状态契约、retry 防重复与恢复测试；构建/E2E/专项 PASS |
| A00 AI 多 Agent 维护契约 | COORD | DONE | `AGENTS.md` V1.1、分支与单写者协议 |
| A01 GitHub 自动同步 | COORD | DONE | `.agents/skills/github-auto-sync/` |
| PHASE3-20261113 环境可移植性、生命周期与清理 | CORE/WORKER/QA | DONE | 阶段化启动日志、gRPC Shutdown/join、Docker-first 缓存工具镜像、路径清理；构建/E2E/lease/health PASS |
| PACKAGE-A-20261116 多人平台基础数据模型与 API 契约 | CORE/COORD | DONE | Project/成员/Agent schema、只增迁移、Project-first OpenAPI、契约测试与交接；Docker/PG16/E2E PASS |
| PACKAGE-B-20261116 Project API 与权限 | CORE | DONE | Project/成员/Agent C++ 路由、owner/editor/viewer 授权、最后 owner 与 active Run 移除保护、脱敏审计；Docker-first 全量测试 PASS |
| PACKAGE-C-20261116 共享 Conversation 与单 active Run 切换 | CORE | DONE | 已 rebase 到 Package B；Project-first Conversation、target Agent 发送、Project member Run/SSE 权限、单 active Run 与 2H+2A 测试；Docker-first 全量测试 PASS |
| PACKAGE-D-20261116 Project-first 多用户前端 | WEB | DONE | Project 切换/创建、成员/Agent 管理、共享 Conversation、target Agent 发送、共享 Run SSE、角色交互控制；状态测试与 headless 浏览器 E2E PASS |
| PACKAGE-E-20261116 2H+2A 验收与稳定性 | QA/CORE | DONE | 双浏览器 owner/editor + 两 Agent 同会话、双方 SSE、权限矩阵、并发 409、幂等、迁移重放；Docker-first 全量 PASS |
| PACKAGE-F-20261116 交付、演示与交接 | QA/COORD | DONE | Docker-first demo seed、2H+2A 手工/自动验收入口、健康证据、Runbook、验收记录与最终交接 |
| HOTFIX-20261116 MVP 合并审查阻塞 | CORE/QA | DONE | UUID 严格格式校验、双独立浏览器 2H+2A 竞态修复、Project 归档契约缺口记录；全量/浏览器/health PASS |
| A02 项目级免重复审批 | COORD | DONE | `.agents/skills/project-auto-approval/`、`.codex/config.toml` |
| HOTFIX-20261117 共享历史轮询竞态 | WEB/QA | DONE | 防止较早的慢响应覆盖较新的共享消息快照；修复 Windows 浏览器 profile 清理误报；全量/浏览器 PASS |
| HOTFIX-20261118 SSE 事件序号与窄屏回归 | CORE/WEB/QA | DONE | appendEvent 强制连续序号；跳号/乱序专项 PASS；窄屏侧栏关闭修复；Docker/E2E/Playwright PASS |
| DOC-20261117 当前事实与交付基线校准 | COORD | DONE | 版本/迁移/前端接入/push 状态、归档与幂等边界、UTF-8 长度语义修正；契约与本地验证通过 |
| IMP-20261119 Run 归属与发送幂等合同 | CORE/COORD | DONE | `client_request_id` 必填、`runs.initiated_by_user_id`、008 迁移、retry/取消权限、OpenAPI 1.0.1；Docker 全量与双浏览器 2H+2A PASS；已合并 `main` |
| CORE-20261120 Conversation 实时链路 | CORE/WEB/QA | DONE | 009 `conversation_events`、Conversation `run.available` SSE/回放、C++ 事务写入、前端真实 target Agent、2.5 秒轮询兜底；专项延迟约 515ms，retry 事件与幂等不重复写入 PASS，Docker/浏览器/health PASS |
| CORE-20261120 PostgreSQL 连接池 | CORE/QA | DONE | 默认 8 连接、5s 获取超时、5s TCP 建连超时、30s 空闲验证、RAII 归还；256 请求/32 并发、PostgreSQL 重启恢复与 connect_timeout PASS |
| PERM-20261121 Project 权限加固、审计读取与归档 | CORE/WEB/QA | DONE | 集中式 role × action、CheckPermission 显式 Project 上下文与 archived 状态、成员移除 Agent 映射清理、owner-only 脱敏审计 API/UI、Q4-B 单向软归档、legacy 归档建会话 409；Docker 全量/API/权限 RPC/浏览器/health PASS |
| TEST-20261123 实时链路、连接池与运行时审查 | CORE/QA | DONE | 本地工具链全量构建；Conversation/Run SSE、双浏览器 2H+2A、Project 权限/归档、审计参数校验、256/32 连接池压力、迁移重放和 connect_timeout PASS；见 `docs/handoffs/TEST-20261123-runtime-review.md` |
| D13-20261125 Agent 归属与不可信输入 | CORE/WORKER/QA | DONE | Permission RPC Run 发起者校验、Worker 归属上下文、消息不可信输入边界、跨项目/提示注入专项；Docker 全量 PASS；见 `docs/handoffs/D13-20261125-agent-attribution-untrusted.md` |
| T0-20261126 实时状态与 gap 恢复 | WEB/QA | DONE | S1+P0+T0：原生 JS 最小 store/reducer、Run/Conversation seq gap 快照恢复、重复事件去重；Docker 全量、前端状态和双浏览器 2H+2A PASS；见 `docs/handoffs/T0-20261126-realtime-state-gap.md` |
| MVP-CLOSEOUT-20261126 Run Owner 与 retry 目标 | CORE/WEB/QA | DONE | Run 响应增加推导 `agent_owner_id`；新增 GET Run；发送/retry 响应返回真实 `target_agent_id`；前端 retry 使用服务端目标 Agent；Docker 全量 PASS；见 `docs/handoffs/MVP-CLOSEOUT-20261126-run-owner-retry.md` |
| MVP-CLOSEOUT-20261126 Query Integrity | CORE/WEB/QA | DONE | DB1+PG1+Q1+R1：010 唯一索引、消息分页、RunEvent 上限、查询完整性；Docker 全量/浏览器/health/lease PASS；MVP-45 不纳入本次 P0；见 `docs/handoffs/MVP-CLOSEOUT-20261126-query-integrity.md` |
| M2-H05-20261130 缺口草稿、确认及版本 | CORE/WEB | DONE | P1+T1：owner-only 写入与确认；当前草稿、不可变确认版本、审计和缺口卡 UI；T2 草稿修订历史后置 |
| HOTFIX-20261201 会话轮询重复动画 | WEB/QA | DONE | 轮询仅在消息变化时重绘；空增量与未变化快照不再重播入场动画；前端状态/语法检查 PASS |
| HOTFIX-20261205 房间插件 Unix Socket 卷初始化 | CORE/QA | DONE | 初始化服务修复 `nocopy` 卷属主；容器定位改用 Docker Compose labels；真实 overlay + Python 插件发现/调用回归通过。GitHub CI 47634217175 全绿；见 `docs/handoffs/HOTFIX-20261205-room-plugin-ipc.md` |

## Gate 结果

- Gate 1 契约门禁：PASS
- Gate 2 纵向链路门禁：PASS
- Gate 3 安全与可靠性门禁：PASS
- Gate 4 交付门禁：PASS（Docker-first 构建、E2E、lease 与 health 验证）
- Gate 5 最小多人 MVP：PASS（双浏览器 2H+2A、双方 SSE、权限矩阵、迁移重放与单用户回归）

## L2 后续任务

| 任务 | 建议主责 | 状态 | 说明 |
|---|---|---|---|
| L2-01 中心化多用户部署 | QA | TODO | HTTPS、账号管理、Worker 扩容、备份 |
| L2-02 Project / ProjectMember | CORE | DONE | Package A/B/C 完成契约、迁移、成员/Agent 管理、共享 Conversation、Project member 运行权限；D/E 前端与 2H+2A 验收 PASS |
| L2-03 私有 Conversation | CORE/WEB | TODO | 共享 Agent、每人独立会话上下文 |
| L2-04 会话级 SSE | CORE/WEB | DONE | Conversation `run.available` + 既有 Run SSE 已实现并通过专项/双浏览器验收；2.5 秒轮询仅作兜底 |
| L2-05 Task / Handoff | COORD/CORE | TODO | 第二协作阶段 |
| L2-06 双 Owner / 双 Agent | COORD | DONE | 2H+2A、多 Owner 角色保护、双 Agent 选择与单 active Run 已验收；多 Run 并行后置 |
| L2-07 第二模型 Provider | WORKER | TODO | 保持统一错误模型 |
| L2-08 锁粒度优化（5B） | CORE/QA | TODO | 同 Project 写吞吐成为瓶颈时，将 Project 行锁收窄为 Conversation 级锁并对 membership/Agent 授权行加共享锁；保持固定锁顺序、active Run 409 和死锁回归；当前 5A 继续使用 |

## 变更规则

任务状态、主责、写入范围或依赖发生变化时，必须更新本文件，并在 `docs/handoffs/` 建立对应交接。
