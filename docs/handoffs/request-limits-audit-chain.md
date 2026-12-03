# 限流与审计链

- 状态：REVIEW
- CONTRACT-CHANGE-REQUEST：复用现有 `429 RATE_LIMITED`。两个 SSE 入口共享每 Core 200 个名额。登录按直连 IP 每分钟 8 次，已认证写入按用户每分钟 240 次，由 PostgreSQL 在 Core 之间共享。时间窗口以 PostgreSQL 时钟对齐自然分钟。反代部署时，同一代理的登录共享 IP 额度。
- PostgreSQL 迁移 015 为脱敏审计按序封链，历史记录以迁移时的数据为基线。链头行锁串行化追加，与审计所在事务共同提交或回滚。项目审计查询保留原响应与授权。
- 运维在 PostgreSQL 执行 `SELECT verify_audit_chain();`，返回布尔值。校验覆盖中间行修改、缺失与尾部截断。能同时重写所有记录和链头的数据库管理员可重建链，跨信任域证明需要外部保存可信链头。
- 验证：单独构建本次暂存源码，双 Core 共用已有审计数据的测试库，先后启动验证 015 回填与重放。`tests/request_limits.py` 验证共享登录和写入计数、Run 与 Conversation 共用单 Core 上限及断开后的名额释放。`tests/audit_chain.sql` 验证追加、修改检测、尾部删除检测与回滚。另验证项目审计接口继续过滤无权读取的私密房间。
