# A17 · 一台云主机上的一个月试用部署（无域名 / 未备案）

适用场景：已购买 1 个月中国大陆云服务器（推荐 2C4G 及以上），还没有域名或 ICP 备案，先给 3 位左右开发者与受邀试点用户试用。

> 未备案域名走 80/443 会被云厂商阻断，Caddy 自动 HTTPS 也无法签发。因此试用期采用 **IP + 高位端口 + dev compose（HTTP）**，并且**必须用安全组把端口限制在试用者 IP**。正式上线请改用 `docs/runbook/A16-production.md`。

## 1. 服务器与安全组

- 系统：Ubuntu 22.04 / 24.04（其他发行版请换成对应包管理命令）。
- 安全组入站规则：
  - `22/tcp`：只放行你自己的管理 IP。
  - `18080/tcp`：只放行试用者 IP（没有固定 IP 时至少不要对 `0.0.0.0/0` 开放）。
  - **不要**开放 `5432`、`8080`、`50051`。
- 2C4G 首次构建 C++ 约 10–20 分钟；如构建时报内存不足，先加 2G swap，或把 `server/Dockerfile` 的 `cmake --build /build -j2` 改成 `-j1`。

## 2. 安装 Docker

```bash
curl -fsSL https://get.docker.com | sh -s -- --mirror Aliyun
systemctl enable --now docker
docker compose version
```

拉取镜像慢时，在云厂商控制台获取 Docker 镜像加速地址并写入 `/etc/docker/daemon.json` 后 `systemctl restart docker`。

## 3. 获取代码

```bash
git clone https://github.com/ziji-yx/ai-workspace-v2.git /opt/ai-workspace-v2
cd /opt/ai-workspace-v2
git log --oneline -1
```

## 4. 生成 `.env`

```bash
cp .env.example .env
chmod 600 .env
```

编辑 `.env`，至少设置（等号两边不要加空格）：

```ini
# 云主机公网 IP
HTTP_HOST_PORT=18080
APP_ORIGIN=http://8.148.152.127:18080

# 两个随机密钥（各 64 位十六进制）
# openssl rand -hex 32
GRPC_WORKER_TOKEN=<64位随机十六进制>
ACCOUNT_BOOTSTRAP_KEY=<64位随机十六进制>

POSTGRES_PASSWORD=<强密码，仅字母数字，避免破坏 DATABASE_URL>
COOKIE_SECURE=false
DISABLE_DEMO_ACCOUNTS=true

# 真实模型（DeepSeek 为例）；只用 Mock 则保持 MODEL_PROVIDER_TYPE=mock
MODEL_PROVIDER_TYPE=openai_compatible
MODEL_PROVIDER_NAME=DeepSeek
MODEL_PROVIDER_BASE_URL=https://api.deepseek.com/v1
MODEL_PROVIDER_MODEL=deepseek-chat
MODEL_API_KEY=sk-...
```

说明：

- `MODEL_API_KEY` 只注入 Worker 环境，不会进入前端/仓库；不要提交 `.env`。
- `DISABLE_DEMO_ACCOUNTS=true` 会在启动时禁用内置 `demo` / `other` 演示账号，公网试用必须打开。
- `APP_ORIGIN` 必须与浏览器地址栏的协议、主机、端口**完全一致**（`http://8.148.152.127:18080`），否则登录会被拒绝。

## 5. 构建并启动

```bash
docker compose --env-file .env -f deploy/docker-compose.yml up -d --build
docker compose --env-file .env -f deploy/docker-compose.yml ps
curl -fsS http://127.0.0.1:18080/api/v1/health
```

三个服务（postgres/core/worker）都应为 healthy，health 返回 `{"status":"ok",...}`。

## 6. 首次开户与邀请

1. 浏览器打开 `http://8.148.152.127:18080`。
2. 点击登录页的「初始化工作台」（仅当设置了 `ACCOUNT_BOOTSTRAP_KEY` 且尚未开户时出现）。
3. 输入环境变量里的 `ACCOUNT_BOOTSTRAP_KEY`，创建第一个账号（工作台所有者）。
4. 项目 Owner 可在应用内给同事签发账号邀请；或让同事用邀请码开户后加入项目。
5. 验证 `demo` / `demo1234` 已无法登录。

## 7. 日常运维

```bash
cd /opt/ai-workspace-v2
# 日志
docker compose --env-file .env -f deploy/docker-compose.yml logs -f --tail=100 core worker
# 重启
docker compose --env-file .env -f deploy/docker-compose.yml restart core worker
# 手动备份（dev compose 项目名 ai-workspace-v2）
docker compose --env-file .env -f deploy/docker-compose.yml exec -T postgres \
  pg_dump -U workspace -d workspace --clean --if-exists | gzip > backup-$(date +%Y%m%d-%H%M%S).sql.gz
```

- 访问 `http://8.148.152.127:18080` 打不开：先查安全组是否放行 `18080` 给当前 IP、`docker compose ps` 是否 healthy。
- 登录报 Origin 错误：检查 `.env` 的 `APP_ORIGIN` 与地址栏是否完全一致。
- 模型报错 `MODEL_PROVIDER_ERROR`：检查 `.env` 的 BASE_URL/MODEL/MODEL_API_KEY 并重启 worker。
- 构建被 OOM kill：加 swap 或改用 `-j1`。
- 构建报 `load metadata for docker.io/drogonframework/drogon` 超时：国内网络拉 Docker Hub 大镜像不稳定，重试一次；仍失败时在 `/etc/docker/daemon.json` 配置镜像加速源后 `systemctl restart docker` 再构建。
- 构建 worker 时 `apt-get update` 报 `NO_PUBKEY`：基础镜像内的 Debian 源密钥/网络问题；仓库已改为 worker 运行镜像不再执行 apt（只从构建阶段拷贝 CA 证书、以数字 UID 10002 运行），重新 `git pull` 后重试即可。core 构建阶段的 Ubuntu 源已默认切到 `mirrors.aliyun.com`，可用 `--build-arg APT_MIRROR=...` 覆盖。
- 构建阶段 `go mod download` 慢或失败：重试；或配置 Go 模块代理（`GOPROXY=https://goproxy.cn,direct`）后再构建。

## 8. 一个月后转为正式部署

1. 续费到累计 ≥3 个月（满足 ICP 备案的包月时长条件）。
2. 买域名并完成实名 + ICP 备案（约 2–4 周），网站正式开通后 30 日内完成公安联网备案。
3. 按 `docs/runbook/A16-production.md` 切换到生产 compose（HTTPS/443、`COOKIE_SECURE=true`），用 `backup-db.sh` / `restore-db.sh` 迁移数据。
