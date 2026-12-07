# Agent 房间消息工具与独立 Run

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责：COORD（Core、Worker、Web、QA）
- CONTRACT-CHANGE-REQUEST：REST 1.13.0、Proto 1.5.0 和迁移 021。新增消息查阅工具和独立 Run，沿用已有租约与 SSE。

## 使用

- Agent Owner 在「房间协作 → Agent 房间工具委托」授权「查阅与搜索房间消息」。支持工具调用的模型可读取最近消息，或在最近 2000 条已完成消息中进行区分大小写的字面搜索。消息数据限当前房间及本次 Run 的上下文截点。
- 选择目标 Agent，在输入框填入提示词并点「仅启动 Run」。Core 保存运行输入及发起者。房间聊天记录显示 Agent 回复，提示词作为本次运行输入单独保存。
- 迁移 021 保留旧消息触发 Run 和文档委托。部署时先更新 Worker，再更新 Core。

## 验证

- 构建通过。REST 契约、Go 单测及 vet、前端状态测试通过。
- 房间工具专项覆盖正确房间、字面匹配、无委托、撤销及错误租约，也覆盖独立启动幂等、单活跃 Run、取消后重试及提示词回放。
- 隔离 Docker 实例验证 Go Worker 收到独立提示词、Agent 回复通过 SSE 完成、聊天记录只新增 Agent 回复。原有发送、取消、重试与 SSE 回归通过。迁移 021 重放与审计链校验通过。
