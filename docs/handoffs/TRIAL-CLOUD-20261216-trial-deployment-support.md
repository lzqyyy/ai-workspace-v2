# Handoff: TRIAL-CLOUD-20261216 无备案公网试用部署支持

- 状态：DONE
- 主责 Agent：QA
- 分支 / 提交：main（fork `ziji-yx/ai-workspace-v2`）
- 开始时间：2026-12-16
- 完成时间：2026-12-16

## 目标

用户已购买 2C4G 云服务器（公网 IP），一个月内不备案，需要一套可复制的试用部署说明，并让 dev compose 支持真实模型与禁用演示账号。

## 完成内容

- `deploy/docker-compose.yml`（dev compose）：core 增加 `DISABLE_DEMO_ACCOUNTS`、`MODEL_PROVIDER_TYPE/NAME/BASE_URL/MODEL`、`ALLOW_INSECURE_MODEL_URL`；worker 增加 `MODEL_API_KEY`、`ALLOW_INSECURE_MODEL_URL`。默认仍为 mock、演示账号可用，不影响本地验收。
- `.env.example`：补充 `HTTP_HOST_PORT`、`GRPC_WORKER_TOKEN`、`DISABLE_DEMO_ACCOUNTS`、模型 Provider 变量说明。
- 新增 `docs/runbook/A17-trial-cloud.md`：安全组、Docker 安装、代码获取、`.env` 填写、构建启动、首次开户、演示账号禁用确认、备份与常见问题。
- `README.md`：增加“一个月试用部署（无域名 / 未备案）”指向 A17。

## 验证命令与结果

- `docker compose --env-file .env.example -f deploy/docker-compose.yml config -q` → PASS。
- 本地以临时 env（`DISABLE_DEMO_ACCOUNTS=true`、`HTTP_HOST_PORT=18081`、`APP_ORIGIN=http://127.0.0.1:18081`、`GRPC_WORKER_TOKEN`、`ACCOUNT_BOOTSTRAP_KEY`、`MODEL_PROVIDER_TYPE=mock`）起 dev compose：
  - `/api/v1/health` → `{"database":"ok","status":"ok","version":"1.0.0"}`；
  - `GET /api/v1/auth/bootstrap` → `{"available":true}`；
  - `demo/demo1234` 登录 → 401（演示账号已禁用）；
  - `POST /api/v1/auth/bootstrap` 创建 alice → 201，自动得到 1 个 Project；
  - 登录 → 建 Agent → 建 Conversation → 发消息（202）→ Worker 完成、返回 Agent 消息 → PASS。
- 测试栈及临时 env/脚本已清理，未提交任何真实凭据。

## 契约变更

无。REST/Proto/SSE/DB 契约未变；仅 dev compose 环境变量透传与文档。

## 已知问题与风险

- 该组合仅用 Mock Provider 验证；真实 DeepSeek 调用尚未在本机验证（需要用户 API Key）。
- dev compose 走 HTTP 明文：仅限安全组白名单内的内部试用，正式上线请使用 A16 生产栈。

## 下一任务建议

- 用户在实际云主机上按 A17 部署后，检查容器日志与首次开户结果。
