# 房间实时协作、审计界面与反代限流

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责：COORD（Core、Web、QA）
- CONTRACT-CHANGE-REQUEST：REST 1.15.0 向现有 Conversation SSE 增加 `room.workspace.changed`。复用现有权限、游标与事件表。管理者接受自己的人工提案返回 403。

## 行为与部署

- 只有具备原有房间审阅权限的其他管理者可以接受管理者本人发出的人工提案。保留拒绝提案和现有 Agent 提案审阅流程。
- 在线房间协作区收到 SSE 后重读快照。事件不携带正文、提案内容、邀请对象或房间码。草稿及原基准版本在实时刷新期间保留。
- 有房间访问权的 Project Owner 可在「房间协作 → 房间审计」查看脱敏记录和全局审计链诊断。断点 ID 由服务端按房间权限裁剪。
- `TRUSTED_LOGIN_PROXIES` 默认为空。启用方式见[运维手册](../runbook/A14-operations.md#反代下登录限流)。
- 发送端沿用单目标 Agent 和单活动 Run 冻结契约。插件绑定与试点身份继续按已批准 PRD 执行。

## 验证

- 隔离 Docker 构建通过。文档审阅、房间权限及邀请码、Conversation SSE 的 Run 发现与回放回归通过。
- 双浏览器验证文档和提案实时刷新、保存中的草稿保护、禁止自审接受以及房间审计可见性。
- HTTP 限流回归验证直连忽略转发头、可信代理下独立客户端额度、头部前缀不会改变额度归属、等价 IPv6 表示共享额度。REST 契约、前端语法和状态回归通过。
