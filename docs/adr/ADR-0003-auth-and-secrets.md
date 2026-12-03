# ADR-0003：会话认证、权限与密钥边界

- 状态：Accepted
- 日期：2026-11-10
- 决策者：COORD

## 决策

- 浏览器认证使用同源 HttpOnly、SameSite=Lax 的随机会话 Cookie。
- 仅保存会话令牌的 SHA-256 摘要；密码使用 PBKDF2-HMAC-SHA256、独立盐和 120000 次迭代。
- 所有资源查询以服务端当前用户 ID 作为查询条件；未命中与无权限对外使用最小信息。
- 两条 SSE 每次读取前复验原登录会话和资源权限。复验只读，不刷新会话的最后活动时间。
- Worker 使用部署注入的独立 `GRPC_WORKER_TOKEN` 认证 C++ gRPC 调用，使用短期 Job 租约访问具体任务。Core 缺少有效配置时启动失败。该凭据仅用于隔离网络内的 Core、Worker 和指定测试客户端。
- 模型密钥只从 Worker 环境变量读取；数据库只保存 `secret_ref` 名称，不保存密钥值。
- 普通日志和审计仅记录资源 ID、request_id、错误码和结果，不记录消息正文、Authorization 或密钥。
- 登录按 Core 直连 IP 每自然分钟 8 次，已认证 HTTP 写入按用户每自然分钟 240 次，计数由 Core 实例共享。Run 和 Conversation SSE 共用单 Core 200 个连接名额，拒绝时使用既有 `429 RATE_LIMITED`。
- 迁移 015 为已有脱敏审计建立基线，并在每次追加时更新 PostgreSQL 链头。运维可用 `SELECT verify_audit_chain();` 检查记录、顺序和链头。项目审计查询沿用私密房间过滤。

## 影响

- 50051 与 5432 不发布到宿主机公网。
- 生产必须由 HTTPS 反向代理到 C++ 8080，并将 Cookie 标记 Secure。
