# Handoff: HOTFIX-20261201 会话轮询重复动画

- 状态：DONE
- 主责 Agent：WEB / QA
- 分支 / 提交：`agent/core/m2-h05-gap-version`
- 开始时间：2026-12-01（香港时间）
- 完成时间：2026-12-01（香港时间）

## 目标

修复部署后共享会话在 2.5 秒轮询时反复重建消息 DOM、重播 `.message` 入场动画的问题。保持 SSE、轮询兜底和历史恢复行为不变。

## 根因

`loadMessages()` 每次轮询都无条件调用 `renderMessages()`，后者使用 `replaceChildren()` 重建全部消息；消息未变化时也会重新创建节点，触发 CSS `appear` 动画。

## 修改范围

- `frontend/app.js`
- `tests/frontend_state_test.js`
- `docs/TASK_BOARD.md`
- `docs/handoffs/HOTFIX-20261201-message-rerender.md`

## 验证命令与结果

- `node --check frontend/app.js`：PASS。
- `node tests/frontend_state_test.js`：PASS；新增空增量轮询和未变化快照断言。
- `git diff --check`：PASS。
- `./scripts/test.ps1 -Docker`：未运行；当前环境 Docker daemon 与 Go 工具链不可用。

## 已知问题与风险

- 该修复保持 2.5 秒轮询作为 SSE 兜底，但未变化时不再刷新消息 DOM。
