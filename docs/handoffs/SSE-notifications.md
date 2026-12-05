# SSE PostgreSQL notifications

- 状态：实现完成，双实例回归通过，同负载基准待验证
- 主责：CORE / COORD
- 范围：Run 和 Conversation SSE、数据库通知迁移与回归检查。
- CONTRACT-CHANGE-REQUEST：新增内部 PostgreSQL 通知触发器，事务提交后只发送流类型和 ID。公开 SSE 契约和现有表结构保持兼容。
- main-v2 采用按房间转发事件正文和订阅者溢出补读。Workspace 复用已持久化的逐流游标，由触发器通知各 Core 实例，各订阅者通过原有授权查询补读。
- 每个 Core 使用一个专用监听连接，最多积压 512 个不同键的唤醒。监听建立、重连或积压溢出时补读活动订阅。每 15 秒继续检查会话权限、补读并维持连接。
- 注销在撤销会话的同一 SQL 语句中发送内部会话 ID。各 Core 唤醒该会话的 Run 和 Conversation SSE，两条流重验会话后关闭。
- 双实例回归使用同一主机名的两个 Core 端口和同一测试数据库，暂停测试 Worker，再将 `BASE_URL`、`WORKSPACE_SSE_BASE_URL` 指向两个实例，运行 `python tests/conversation_realtime.py`。
- 双实例回归覆盖两个 Core 交替写入、4 路 Conversation 实时订阅、Run 取消实时通知、重复发送、重试、回放、viewer 和非成员的权限，以及在一个 Core 注销后关闭另一个 Core 上的两类流。首次回归中 4 路订阅最慢 47.2 ms。持续慢客户端、通知队列压满和数据库查询压力的对照压测仍待验证。
