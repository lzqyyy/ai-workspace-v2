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
- REST 1.11.0 与迁移 019 增加房间审计诊断。Project Owner 还须满足房间访问权限。房间与 Run 审计沿用项目接口的脱敏字段。结果标明校验覆盖全局链，失败原因可见，断点 ID 仅在定位到当前房间的留存记录时返回。数据库运维可用 `SELECT * FROM audit_chain_diagnostics();` 查看内部断点序号。接口按调用者每分钟限八次，诊断 SQL 上限五秒。
- GitHub CI 对 push 和 pull request 执行 Docker 回归及已跟踪文件的常见凭据模式检查。工作流使用只读仓库权限，测试 Worker 令牌由既有初始化脚本生成。
- 试点账号由部署运维通过 `workspace_server --provision-user` 创建，凭据从标准输入读取。Core 复用独立随机盐的 PBKDF2-HMAC-SHA256，写入时记录脱敏审计。预置成功的账号可用现有登录入口，项目和房间分别授权。
- REST 1.16.0 与迁移 024 增加受部署密钥保护的首次网页开户，以及 Project Owner 向指定用户名签发的账号邀请。邀请码只保存摘要、限时一次有效。账户与所授权 Project 成员资格原子创建，仅受邀房间仍需独立授权。

## 影响

- 50051 与 5432 不发布到宿主机公网。
- 生产必须由 HTTPS 反向代理到 C++ 8080，并将 Cookie 标记 Secure。
