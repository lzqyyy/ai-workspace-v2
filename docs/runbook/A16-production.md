# A16 公网生产部署（单机 Docker Compose + Caddy）

本 runbook 对应方案 A：一台云主机 + Docker Compose + Caddy 自动 HTTPS，面向 10 人以内团队试点。
它复用现有 Core/Worker/PostgreSQL/room-plugin 运行时，只新增生产编排、TLS 入口、生产开关和备份恢复脚本，不修改任何业务契约。

## 1. 拓扑与暴露面

```text
Internet :80/:443
  -> caddy (TLS, 自动 ACME, SSE flush_interval -1)
       -> core:8080 (仅 edge 网络固定 IP 172.28.0.3)
            -> postgres:5432 (仅 internal 网络)
            -> worker:50051 (仅 internal 网络)
            -> room-plugin-runner (unix socket, 无网络)
```

| 服务 | 对外端口 | 说明 |
|---|---|---|
| caddy | 80 / 443 | 唯一公网入口；80 用于 ACME 与跳转，443 为 HTTPS |
| core | 无 | `expose` 8080/50051，不发布宿主机端口 |
| worker | 无 | 只出站访问模型与 core |
| postgres | 无 | 仅内部网络，卷 `workspace_pgdata` |
| room-plugin-runner | 无 | `network_mode: none`，只读根文件系统 |

生产模式与本地开发的差异（由 `deploy/docker-compose.production.yml` 强制）：

- `COOKIE_SECURE=true`；`APP_ORIGIN` 必填且必须与域名一致（无尾斜杠）。
- `DISABLE_DEMO_ACCOUNTS=true`：Core 启动时把 `demo`/`other` 置为 `disabled` 并撤销其会话，审计写入 `auth.demo_accounts.ensure_disabled`。
- `TRUSTED_LOGIN_PROXIES=172.28.0.2`（Caddy 固定 IP），登录限流按真实客户端 IP 计算。
- 模型 Provider 由 `MODEL_PROVIDER_*` 环境变量在 Core 启动时写入默认 Provider 行（`model_provider.configure`），API Key 只注入 Worker。
- 只发布 Caddy 的 80/443；`5432`、`50051` 不发布。

## 2. 前置条件

1. 云主机：Ubuntu 22.04/24.04，建议 2 vCPU / 4 GB 内存 / 20 GB 磁盘（C++ 编译峰值约 1.5–2 GB）。
2. 域名：A 记录指向主机公网 IP；主站 80/443 可被公网访问。**中国大陆地域需要 ICP 备案，否则 80/443 会被云厂商阻断**；未备案时选香港/新加坡等地域。
3. 安全组 / 防火墙：只放行 TCP 22（建议限制来源）、80、443；不要开放 5432、8080、50051。
4. 安装 Docker Engine 24+ 与 Compose v2 插件（`docker compose version` 可见版本）。
5. 主机上没有其它服务占用 80/443（如已有 Nginx 先停用或改端口）。

## 3. 上传代码

本地目录 `ai-workspace-v2-main/` 是交付目录（可能没有 `.git`）。推荐打包上传：

```bash
# 本地执行（PowerShell 中可用 tar 或 scp -r）
tar --exclude='.env' --exclude='.env.production' --exclude='backups' --exclude='build' -czf ai-workspace-v2.tar.gz ai-workspace-v2-main
scp ai-workspace-v2.tar.gz root@SERVER_IP:/opt/
ssh root@SERVER_IP 'cd /opt && tar xzf ai-workspace-v2.tar.gz && mv ai-workspace-v2-main ai-workspace-v2'
```

也可以在有 Git 时直接 `git clone` 到 `/opt/ai-workspace-v2`。

## 4. 生成并填写配置

```bash
cd /opt/ai-workspace-v2
bash deploy/init-env.sh your.domain.com
nano .env.production
```

`init-env.sh` 会生成 3 个随机 64 位十六进制密钥（PostgreSQL 密码、gRPC Worker 令牌、网页初始化密钥），并把域名写入 `DOMAIN`/`APP_ORIGIN`。随后必须手动填写：

| 变量 | 说明 |
|---|---|
| `MODEL_PROVIDER_BASE_URL` | OpenAI 兼容接口，必须 `https://`；DeepSeek 为 `https://api.deepseek.com/v1` |
| `MODEL_PROVIDER_MODEL` | 模型名；DeepSeek 为 `deepseek-chat` |
| `MODEL_API_KEY` | 模型 API Key；只注入 Worker 容器，不进入 Core/前端/数据库 |
| `MODEL_PROVIDER_TYPE` | 默认 `openai_compatible`；仅本地无 Key 冒烟时可临时设 `mock` |
| `ACCOUNT_BOOTSTRAP_KEY` | 首次网页开户密钥；留空可关闭网页开户，改用第 6 节 CLI |
| `MODEL_PROVIDER_NAME` | 展示名，可留默认 `DeepSeek` |

确认 `.env.production` 权限：`chmod 600 .env.production`。不要提交到 Git。

> 说明：Core 会在启动时更新默认 Provider 行（`00000000-0000-4000-8000-000000000001`），名称/类型/base_url/模型随之变化；已显式指定其它 `model_provider_id` 的 Agent 不受影响。现有库若已存在同名 Provider 冲突，启动会报错，请换一个 `MODEL_PROVIDER_NAME`。

## 5. 启动

```bash
bash deploy/prod-up.sh
# 首次构建 C++/Go 镜像约 5–15 分钟；查看状态
docker compose --env-file .env.production -f deploy/docker-compose.production.yml ps
docker compose --env-file .env.production -f deploy/docker-compose.production.yml logs -f core
```

启动成功的日志特征：

```text
startup stage=startup.policy
demo accounts disabled seen=2 newly_disabled=2
model provider configured type=openai_compatible model=deepseek-chat
startup stage=http.start
```

随后检查公网入口：

```bash
curl -fsS https://your.domain.com/api/v1/health
```

首次签证书需要 80/443 可达；失败时看 `... logs -f caddy`（常见原因：DNS 未生效、80 被占用、大陆未备案）。

## 6. 首次开户与登录

- 浏览器打开 `https://your.domain.com`。
- 因 `ACCOUNT_BOOTSTRAP_KEY` 已设置且无真实用户，登录页会显示“初始化工作台”。点击后输入部署密钥、用户名、显示名、密码（≥8 位）和项目名，创建 owner 账号并登录。
- 网页初始化只能成功一次；完成后入口自动关闭，之后用用户名/密码登录。

CLI 后备方案（无需网页开户，或 `ACCOUNT_BOOTSTRAP_KEY` 留空时）：

```bash
docker compose --env-file .env.production -f deploy/docker-compose.production.yml \
  exec -T core /app/workspace_server --provision-user <<'EOF'
{"username":"alice","display_name":"Alice","password":"ChangeThisStrongPassword"}
EOF
```

- `demo` / `other` 在生产已禁用，用它们登录返回 401。
- 团队协作：Owner 在项目内用“邀请”签发账号邀请（一次、限时）或房间邀请；受邀者首次登录页用“凭账号邀请码开户”。

## 7. 上线验收清单

```bash
# 1) 健康与连接池
curl -fsS https://your.domain.com/api/v1/health

# 2) 演示账号必须被拒绝（预期 401）
curl -s -o /dev/null -w '%{http_code}\n' -X POST https://your.domain.com/api/v1/auth/login \
  -H 'Origin: https://your.domain.com' -H 'Content-Type: application/json' \
  -H 'X-Request-ID: prod-check-demo' \
  -d '{"username":"demo","password":"demo1234"}'

# 3) 生产栈健康状态
docker compose --env-file .env.production -f deploy/docker-compose.production.yml ps
```

浏览器/接口侧：

- 初始化开户后登录成功，Set-Cookie 含 `Secure; HttpOnly`，刷新后会话保持。
- 新建 Agent 后列表显示模型 Provider 为 `DeepSeek`（或你配置的名称）；发送消息 → Worker 流式完成；Worker 日志无 `MODEL_PROVIDER_ERROR`。
- 房间协作区打开正常；房间插件列表中可见 `document-outline`。
- 通过 Caddy 的 SSE 正常逐条到达（不等待整段结束）；可在浏览器开发者工具 Network 看 `text/event-stream`。
- 重启持久化：`bash deploy/prod-down.sh && bash deploy/prod-up.sh`，账号/项目/文档仍在。

## 8. 日常运维

```bash
# 状态 / 日志
docker compose --env-file .env.production -f deploy/docker-compose.production.yml ps
docker compose --env-file .env.production -f deploy/docker-compose.production.yml logs -f core worker caddy

# 停止（保留数据卷）
bash deploy/prod-down.sh

# 升级：先备份，再拉新代码并重建
bash deploy/backup-db.sh
bash deploy/prod-up.sh     # 会自动重建有变化的镜像；迁移由 Core 启动时幂等执行
```

备份与恢复：

```bash
bash deploy/backup-db.sh
# 输出 backups/workspace-YYYYMMDD-HHMMSS.sql.gz；默认保留 30 天（BACKUP_KEEP_DAYS 可调）
```

建议 cron 每天 03:00 执行并异地保存（对象存储或另一台机器）：

```cron
0 3 * * * cd /opt/ai-workspace-v2 && bash deploy/backup-db.sh >> /var/log/aw2-backup.log 2>&1
```

恢复（会停止 core/worker，覆盖当前数据库，然后重启）：

```bash
bash deploy/restore-db.sh backups/workspace-YYYYMMDD-HHMMSS.sql.gz
# 或跳过确认：... --yes
```

恢复脚本失败时 core/worker 保持停止，避免用半截数据对外服务；修复后执行
`docker compose --env-file .env.production -f deploy/docker-compose.production.yml start core worker`。

密钥轮换：

| 密钥 | 做法 |
|---|---|
| `MODEL_API_KEY` | 编辑 `.env.production` 后重建 worker：`docker compose ... up -d --no-deps --force-recreate worker` |
| `GRPC_WORKER_TOKEN` | 编辑 `.env.production` 后同时重建 core 与 worker（数秒中断）；不要只改一端 |
| `POSTGRES_PASSWORD` | `ALTER USER workspace PASSWORD '...'` → 更新 `.env.production` → 重建 core，或恢复备份后用新密码 |
| `ACCOUNT_BOOTSTRAP_KEY` | 编辑后重启 core；开户完成后该密钥不再能开户，仅作为入口开关 |
| TLS 证书 | Caddy 自动续期，无需手工操作；`caddy_data` 卷必须保留 |

数据卷：`ai-workspace-v2-prod_workspace_pgdata`（数据库）、`ai-workspace-v2-prod_caddy_data`（证书）。  
不要执行 `docker compose ... down -v`，除非明确要清空全部数据。

## 9. 常见问题

| 现象 | 检查 |
|---|---|
| Caddy 证书签不下来 | DNS A 记录是否生效；80/443 是否被安全组或其它程序占用；大陆服务器是否未备案；`logs caddy` |
| 浏览器 502/504 | `core` 是否健康；`logs core`；数据库密码与已存在数据卷是否一致（改过密码却没改库会报 password authentication failed） |
| 写操作 403 | `APP_ORIGIN` 必须是浏览器地址栏的精确 origin（`https://域名`，无尾斜杠、无多余端口） |
| 登录 429 | 每 IP 每分钟 8 次登录限流；等 1 分钟；确认 `TRUSTED_LOGIN_PROXIES` 与 compose 里 Caddy 的边缘 IP 一致 |
| 模型调用失败 | Worker 日志看 `MODEL_PROVIDER_ERROR`；检查 `MODEL_API_KEY`、`MODEL_PROVIDER_BASE_URL` 是否 https、模型名；改完重建 worker 与 core（Core 启动时写 Provider） |
| 启动报 `seed model provider row is missing` | 数据库不是从本仓库 001–025 迁移初始化的，或迁移被手工破坏；用全新库重建 |
| 172.28.0.0/24 子网冲突 | 修改生产 compose 的 `edge` subnet 与两个固定 IP，并同步 `TRUSTED_LOGIN_PROXIES` |
| 想本地先演练 | 用 `PROD_HTTP_PORT=18080 PROD_HTTPS_PORT=18443 DOMAIN=localhost APP_ORIGIN=https://localhost:18443` 并 `curl -k`；`ALLOW_INSECURE_MODEL_URL` 仅用于本地 HTTP 模型 |

## 10. 当前限制

- 单机部署，无多 Core 高可用与自动扩缩容；Worker 可后续按副本扩展但需先评审。
- 模型 Provider 配置走环境变量，尚无管理界面；更换 Provider 需要改 `.env.production` 并重启 core/worker。
- 正式管理员后台（用户禁用/重置密码/审计全文检索）尚未实现；账号邀请与首次开户已可用。
- 备份为全库逻辑备份，未做 PITR；10 人以内试点足够，规模扩大前需升级策略。

## 11. 相关文档

- `docs/runbook/A03-deployment.md`：开发/Compose 架构与网络边界
- `docs/runbook/A14-operations.md`：配置项、升级、回滚、备份
- `docs/runbook/A15-multiplayer-demo.md`：2H+2A 演示
- `deploy/docker-compose.production.yml`、`deploy/Caddyfile`、`.env.production.example`
- `deploy/init-env.sh`、`deploy/prod-up.sh`、`deploy/prod-down.sh`、`deploy/backup-db.sh`、`deploy/restore-db.sh`
