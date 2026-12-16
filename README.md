# AI Workspace V2.0 · 多人多 Agent 基础对话平台

本仓交付当前最小 MVP：两个人类与两个 Agent 在同一 Project、同一共享 Conversation 中协作。浏览器只连接 C++ Core，C++ 是唯一 PostgreSQL 业务写入者，Go Worker 通过 gRPC 领取 Job 并执行 Mock/兼容模型流式调用。

当前状态：`V0.2.0` 已合并 `main`、完成发布门禁并创建 GitHub Release：https://github.com/lzqyyy/ai-workspace-v2/releases/tag/v0.2.0 。`v0.3.0-workspace-room-extension` 候选已完成合并就绪审查，状态为 `PASS / MERGE-READY`，但尚未合并 `main`、尚未创建 tag 或 Release；验收事实见 `docs/acceptance/V0.3.0-workspace-room-extension.md`。

```text
Browser -> C++ HTTP/SSE :8080 -> PostgreSQL :5432
                         \-> gRPC :50051 -> Go Worker -> model HTTPS / mock model
```

## 已实现

- Project 创建/列表/详情、owner-only 软归档与脱敏审计读取；owner/editor/viewer 角色与成员管理。
- Agent 所有权和 Project Agent 映射；只有 Agent owner 能加入自己的 Agent。
- Project-first 共享 Conversation、共享 Message 历史、必填 `target_agent_id`；消息历史默认 100/最大 200 游标分页。
- 新房间支持 Project 共享或仅受邀成员访问，邀请限当前 Project 成员。已有房间沿用 Project 共享。
- 房间协作包括共享文档、版本恢复和变更审阅。Project 可安装和启停插件。房间管理者为指定成员授权文档统计，待审提醒则单独授权给房间后台任务。
- 同一 Conversation 单 active Run；Project + Conversation 行锁与 partial unique index 双重保证，发送/retry 冲突返回 409。
- Project member Run/SSE 权限；owner/editor 操作自己的 Run，owner 可操作任意 Run，viewer 只读。
- 原生 HTML/CSS/JavaScript Project-first 工作台、目标 Agent 选择、Conversation `run.available` 实时发现、共享 Run SSE 与断线回放。
- 2.5 秒消息轮询保留为发现/刷新兜底；新 Run 不再只依赖轮询。
- C++ PostgreSQL 固定上限连接池：复用连接、获取超时、TCP connect_timeout、空闲连接验证、事务回滚与失效连接丢弃。
- Docker-first 启动、Docker/浏览器 E2E、连接池压力、迁移重放、health 与演示脚本。

## 快速启动

```powershell
./scripts/setup-dev.ps1 -Up
```

浏览器打开 `http://localhost:8080`。本地演示账号：

```text
owner:  demo  / demo1234
editor: other / demo1234
```

这些账号只用于本地验收，不得作为生产凭据。

## 公网生产部署

一台云主机 + Docker Compose + Caddy 自动 HTTPS 的方案见 `docs/runbook/A16-production.md`：

```bash
bash deploy/init-env.sh your.domain.com   # 生成 .env.production（随机密钥）
nano .env.production                       # 填写 MODEL_PROVIDER_* 与 MODEL_API_KEY
bash deploy/prod-up.sh                     # 构建并启动，仅 Caddy 暴露 80/443
```

生产栈会自动禁用 `demo`/`other` 账号、强制 `COOKIE_SECURE=true`、把默认模型 Provider 切到环境变量配置的 OpenAI 兼容服务，并包含 room-plugin 运行器与备份/恢复脚本（`deploy/backup-db.sh`、`deploy/restore-db.sh`）。首次网页开户与 CLI 建号见 A16。

## 一个月试用部署（无域名 / 未备案）

未备案、只有公网 IP 时，用 dev compose + 高位端口 + 安全组白名单即可内部试用，见 `docs/runbook/A17-trial-cloud.md`。dev compose 同样支持 `MODEL_PROVIDER_*`（真实模型）与 `DISABLE_DEMO_ACCOUNTS=true`（关闭演示账号），`APP_ORIGIN` 需写成 `http://<公网IP>:<端口>`。

## 2H+2A 本地演示

服务启动后生成/复用演示 Project、两个 Agent、共享 Conversation 和四条消息：

```powershell
./scripts/demo-2h2a.ps1 -Docker
```

脚本输出 `project_id`、`conversation_id`、账号和消息数；重复运行会复用同一演示数据并补齐缺失部分。浏览器中两个账号应能看到同一个 `2H+2A 本地演示` Project 和 `共享协作演示` Conversation。

完整演示步骤见 `docs/runbook/A15-multiplayer-demo.md`。

## 验证

Docker-first 全量：

```powershell
./scripts/test.ps1 -Docker
```

包含契约、Go Worker test/vet、前端状态、连接池并发/归还、单用户 E2E、2H+2A API E2E、Project 权限 fixture、审计、迁移重放与查询完整性检查。

浏览器 E2E：

```powershell
./scripts/frontend-e2e.ps1
./scripts/frontend-2h2a-e2e.ps1
```

浏览器脚本使用本机 Edge/Chrome 的 headless CDP，不新增 npm 依赖；可用 `BROWSER_BIN` 指定路径。

专项：

```powershell
./scripts/test-pool.ps1 -Docker
./scripts/test-migrations.ps1 -Docker
./scripts/test-query-integrity.ps1 -Docker
./scripts/test-health.ps1
./scripts/test-lease.ps1
```

## 证据

![Project-first 工作台](docs/evidence/ui-project-first.png)

![2H+2A 共享协作](docs/evidence/ui-2h2a.png)

- `docs/evidence/ui-project-first.png`
- `docs/evidence/ui-2h2a.png`
- `docs/evidence/demo-2h2a-report.json`
- `docs/evidence/health-response.json`
- `docs/acceptance/V0.2-multiplayer-mvp.md`
- `docs/acceptance/V0.3.0-workspace-room-extension.md`

## 文档索引

- REST：`api/openapi.yaml`
- gRPC：`proto/workspace.proto`
- SSE：`docs/contracts/sse-events.md`
- 错误码：`docs/contracts/error-codes.md`
- 数据设计：`docs/schema/erd.md`
- 部署与运维：`docs/runbook/A03-deployment.md`、`docs/runbook/A14-operations.md`
- 2H+2A 演示：`docs/runbook/A15-multiplayer-demo.md`
- 交接记录：`docs/handoffs/`
- 发布记录：`docs/releases/V0.2.0.md`

## 运行配置

Core 通过 `DB_POOL_SIZE`（默认 `8`）、`DB_ACQUIRE_TIMEOUT_MS`（默认 `5000`）、`DB_CONNECT_TIMEOUT_SECONDS`（默认 `5`）和 `DB_IDLE_VALIDATE_SECONDS`（默认 `30`）控制 PostgreSQL 连接池。

Conversation 和 Run SSE 由 PostgreSQL `LISTEN/NOTIFY` 唤醒。Core 校验权限后，按游标从事件表读取，空闲时每 15 秒检查会话并发送心跳。

## 当前限制

- 未实现 Task/Handoff、通用文件管理、共享记忆、第三方插件加载、诊断、匹配、Agreement、Trial 或多 Run 并行。
- Project 归档为单向软关闭，归档后历史只读；本版没有取消归档。
- 生产部署已提供单机 Compose + Caddy HTTPS 方案；仍缺多 Core 高可用、自动扩缩容、正式管理员后台与 PITR 级备份。
