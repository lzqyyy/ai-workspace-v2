# A14 部署与使用说明 V1.0

## 1. 环境变量

| 变量 | 进程 | 默认值 | 说明 |
|---|---|---|---|
| `DATABASE_URL` | Core | 本地 workspace | libpq conninfo |
| `DB_POOL_SIZE` | Core | 8 | PostgreSQL 连接池上限 |
| `DB_ACQUIRE_TIMEOUT_MS` | Core | 5000 | 从连接池获取连接超时 |
| `DB_CONNECT_TIMEOUT_SECONDS` | Core | 5 | libpq TCP 建连超时 |
| `DB_IDLE_VALIDATE_SECONDS` | Core | 30 | 空闲连接借出前验证阈值；0 表示每次验证 |
| `HTTP_HOST/HTTP_PORT` | Core | 0.0.0.0/8080 | 唯一浏览器入口 |
| `GRPC_HOST/GRPC_PORT` | Core | 0.0.0.0/50051 | 仅内部网络 |
| `MIGRATIONS_DIR` | Core | db/migrations | 启动时幂等迁移 |
| `APP_ORIGIN` | Core | localhost + 127.0.0.1:8080 | 逗号分隔的精确允许源，用于 CSRF Origin 校验 |
| `COOKIE_SECURE` | Core | false | 生产 HTTPS 必须 true |
| `GRPC_ADDR` | Worker | 127.0.0.1:50051 | Core gRPC 地址 |
| `GRPC_WORKER_TOKEN` | Core + Worker | 必填 | 同一 64 字符随机十六进制凭据，由部署注入 |
| `WORKER_ID` | Worker | 主机名-PID | 租约审计标识 |
| `MOCK_DELAY_MS` | Worker | 250 | Mock 片段间隔 |
| `MODEL_TIMEOUT_MS` | Worker | 120000 | 单次模型超时 |
| `MODEL_API_KEY` | Worker | 空 | 仅真实 Provider 使用，禁止提交 |

## 2. Docker 启动

```powershell
Copy-Item .env.example .env
docker compose --env-file .env -f deploy/docker-compose.yml up --build -d
docker compose --env-file .env -f deploy/docker-compose.yml logs -f core worker
```

停止：

```powershell
docker compose --env-file .env -f deploy/docker-compose.yml down
```

保留数据库卷。彻底清理测试数据需显式删除卷，执行前必须确认不会丢失生产数据。

### 预置试点账号

Core 启动并完成迁移后，从已有容器执行运维命令。密码经掩码输入，命令只输出账号 ID、用户名和显示名。

```powershell
@{
    username = Read-Host '试点用户名'
    display_name = Read-Host '显示名'
    password = Read-Host '密码（至少 8 个字符）' -MaskInput
} | ConvertTo-Json -Compress |
    docker compose --env-file .env -f deploy/docker-compose.yml exec -T core /app/workspace_server --provision-user
```

账号使用现有登录入口。项目成员资格由既有入组流程授予，房间管理者可再为项目成员签发房间邀请码。历史 demo 账号仍只供本地验收。

### 封闭试点候选池（Core 迁移 027）

仅在受信任的部署环境执行。先按上一节开通独立账号，取得责任账号 UUID。用真实获准名单逐人核对并定向邀请，不填证件、详细地址、坐标或实时位置。下例中的变量需由运营填入，核验来源是内部名单代号，标签和证据仅填获准公开的信息。每次命令接收一行 UTF-8 JSON，成功返回 id。

```powershell
function Invoke-CandidateAdmin([hashtable]$Record) {
    $OutputEncoding = [Text.UTF8Encoding]::new()
    $Record | ConvertTo-Json -Compress |
        docker compose --env-file .env -f deploy/docker-compose.yml exec -T core /app/workspace_server --candidate-admin
}
Invoke-CandidateAdmin @{action='grant'; project_id=$projectId; pool=$pool}
Invoke-CandidateAdmin @{
    action='invite'; pool=$pool; user_id=$accountId; kind='human'; label=$approvedName
    verification='campus'; verification_source=$rosterCode; tag='React'
    school=$school; city=$city; evidence=$approvedEvidence; terms=$terms; mode='remote'; hours=8
}
```

- 池名与授权项目一致。verification 取 campus 或 community。kind 取 human、agent 或 resource。agent 须附本人有效的 agent_id。resource 须附 contact 联系说明，不能通过资源发起候选沟通。禁止以核验材料代替能力证据。
- 一张档案对应一个标准能力标签，首批标签由 Core 的 matching-options 返回。mode 取 remote、onsite、either。每周 hours 可省略或填 1–168 的整数。学校、城市、能力证据不提供时省略字段。terms 必填，没有额外约束可明确写“暂无”。
- 定向邀请只在对应账号的“候选档案与沟通”出现。本人选择授权并同意发布后才可检索。项目 owner 在项目设置中确认缺口并点击“找协作者”。候选沟通列表与详情通过账号 SSE 通知更新，仍可手动刷新，不授予成员权。结束后只读，退出后双方不可再读。撤回发布后的 30 天只决定阅读期限，不物理删除记录。
- 停用及收回权限分别执行 `Invoke-CandidateAdmin @{action='disable'; profile_id=$profileId}` 和 `Invoke-CandidateAdmin @{action='revoke'; project_id=$projectId; pool=$pool}`。停用不可由本人解除。撤销后重新授权不会恢复旧匹配和对话。
- 当前按试点规模每次最多排 200 条，每页 10 条。收件箱显示最近 50 段沟通及各自最近 50 条消息。查询不设固定过期小时数。具体历史清理周期尚未冻结，不自动删除。

### 反代下登录限流

`TRUSTED_LOGIN_PROXIES` 默认为空，Core 按 TCP 连接来源分配登录额度。使用反代时可填入 Core 直接看到的代理 IP，多个地址用逗号分隔。配置了可信对端后，Core 使用 `X-Forwarded-For` 最后一项的合法 IPv4 或 IPv6 地址。缺失或格式错误时回退到连接来源。

可信反代必须覆盖 `X-Forwarded-For`，例如在 Nginx 中配置 `proxy_set_header X-Forwarded-For $remote_addr;`，或把经过验证的连接来源追加到末尾。仅信任专用于反代的地址，并通过内网或访问控制限制直连 Core。多级代理由直接连接 Core 的反代负责把确认后的客户端 IP 置于末尾。

## 3. 迁移

- Core 启动时按文件名顺序执行 `db/migrations/*.sql`。
- Core 用数据库级迁移锁串行启动迁移，并按 SQL 中记录的 `schema_migrations.version` 跳过已完成项。升级时先停用未使用该锁的旧 Core，避免历史迁移对新约束或数据重复执行。
- 已合并迁移禁止修改，只能新增下一编号迁移。
- 回滚应用使用上一镜像版本；数据库破坏性回滚必须先新增 ADR。

## 4. Docker-first 本地开发

```powershell
./scripts/setup-dev.ps1 -Up
./scripts/test.ps1 -Docker
```

`setup-dev.ps1` 从 `.env.example` 创建缺失的 `.env`、校验 Compose、构建 Core/Worker 与可缓存的 contract-tools 镜像，然后等待健康检查。`test.ps1 -Docker` 在容器中运行契约、Go test/vet、前端检查、连接池压力与 E2E，不要求宿主安装 Python、protoc 或 Go；Go module 缓存使用命名卷复用。E2E helper 通过 `GRPC_ADDR` 使用 Compose 内部地址。

## 5. 可选的本机无 Docker 开发

```powershell
./scripts/build.ps1
./scripts/dev.ps1 -NoBrowser
./scripts/e2e.ps1
./scripts/stop-dev.ps1
```

该路径使用被 Git 忽略的 `.tools/` 工具链；仓库不提交工具或下载缓存。缺少 `.tools/` 时脚本会明确报错并指向 Docker-first 入口。生产不依赖该目录。

## 6. 健康检查

```powershell
curl.exe http://localhost:8080/api/v1/health
```

期望：`{"status":"ok","database":"ok","version":"1.0.0"}`，HTTP 200。数据库不可用时返回 HTTP 503 和 `{"status":"degraded","database":"unavailable","version":"1.0.0"}`；可用 `./scripts/test-health.ps1` 验证停库与恢复。

## 7. 故障排查

| 现象 | 检查 |
|---|---|
| 401 | Cookie 是否被浏览器接受；`APP_ORIGIN` 是否与访问源一致 |
| 403 | 当前用户是否为资源所属 Project 的成员、角色是否允许该操作；写入请求 Origin 是否允许 |
| 任务长期 queued | Worker 日志、`GRPC_ADDR`、50051 内部连通性 |
| SSE 不流动 | 反向代理是否关闭 buffering；Curl 是否可读到 chunk |
| 任务卡 running | 查看 `jobs.lease_until`；超过 30 秒后应被下一 Worker 回收 |
| 模型失败 | 看统一错误码；检查 Worker 环境是否有密钥，禁止打印密钥 |
| 数据库不可用 | Compose Postgres 健康检查、DATABASE_URL、卷权限 |
| C++ 启动失败 | `build/server.err` 或 Compose core 日志；检查迁移目录 |

## 8. 生产注意

- 仅暴露 443，反向代理到 Core 8080。
- 禁止发布 50051/5432。
- 模型密钥通过 Secret 注入 Worker。
- 反向代理、Core、Postgres 使用私有网络和最小权限账户。
- 监控：健康检查、queued 任务年龄、running 租约过期数、失败率、SSE 重连率。
