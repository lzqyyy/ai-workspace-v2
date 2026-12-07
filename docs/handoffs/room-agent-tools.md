# 房间 Agent 委托与文档工具

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责：COORD（Core、Worker、Web、QA）
- CONTRACT-CHANGE-REQUEST：REST 1.9.0 增加房间 Agent 工具委托与提案署名。Proto 1.4.0 增加租约内工具调用和执行上下文工具清单。数据库使用新增迁移。

Agent Owner 为有权访问的房间逐项授权。房间管理者可撤销授权。调用绑定到当前 Run，复核 Project Agent、双方房间权限及范围有效期。提案进入已有人工审阅队列，沿用基准版本检查。当前聊天、提醒和人工提案兼容既有客户端。

## 使用

打开「房间协作 → Agent 文档工具委托」。Agent Owner 可授权「读取共享文档」或「提交变更审阅」，按小时设置有效期。配置了兼容工具调用的模型后，在当前房间向获准的 Agent 发送文档请求。房间管理者可在「变更审阅」查看署名、基准版本和差异，再接受或拒绝。

## 验证

- C++ Core 与 Go Worker Docker 镜像构建、Protobuf descriptor、REST 契约、Go 测试与 vet、前端状态测试通过。
- 空库迁移和重启重放通过，迁移 017 只登记一次。
- `tests/room_agent_tools.py` 在隔离 Core 上通过，覆盖跨房间、跨 Agent、动作隔离、失效租约、撤销、到期、移除邀请、基准版本与重复调用。
- 模拟 OpenAI-compatible 服务验证了模型发起读取及提案、Go Worker 回传工具结果、房间管理者接受提案的完整链路。
- 房间权限、文档审阅、房间插件、双人双 Agent、基础 API 与 SSE 回归通过。模型服务验收使用本地模拟服务。
