# Handoff: PERM-20261206-check-permission-archived-room

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责 Agent：CORE/QA
- 分支 / 提交：agent/core/m2-h05-gap-version / 424f0b1（代码提交 34cffda）
- 开始时间：2026-12-06 20:45 +08:00
- 完成时间：2026-12-06 20:58 +08:00

## 目标

修复集中权限矩阵中的归档 Project 一致性缺陷：所有会修改状态且可由 `CheckPermission` 传入的 action 都必须受 Project active 状态门禁，同时保持未知 action 默认拒绝。

## 完成内容

- 审计 `project_role_allows`、`project_action_changes_state`、`room_role_allows`、`checkPermission` 及相关 REST 调用点。
- 在归档状态门禁中补齐 `run.start`、`room.write`、`room.invitation.accept` 和 `room.plugin.configure`。
- 完整状态变更集合现包含 Project 成员/Agent 管理、归档、Conversation 创建、消息发送、Run 启动/重试/取消、Agent 使用、房间写入/邀请接受/插件配置及能力缺口写入/确认。
- 读 actions 继续按现有成员/角色规则放行；未知 action 仍由 `project_role_allows` 默认拒绝，不存在 fail-open。
- 权限 RPC fixture 新增 archived Project 的 Conversation，并增加 active/archived 对照断言。

## 修改文件

- `server/src/core.cpp`
- `tests/permission_rpc/main.go`
- `scripts/e2e.ps1`
- `docs/TASK_BOARD.md`
- `docs/handoffs/PERM-20261206-check-permission-archived-room.md`

## 契约变更

- 无 REST、Proto、SSE、错误码或数据库迁移变化。

## 验证命令与结果

```powershell
& 'D:\lzqy_\codex\Workspace\ai-workspace-v2\.tools\go\bin\go.exe' test -buildvcs=false ./tests/permission_rpc
./scripts/e2e.ps1 -Docker
./scripts/test.ps1 -Docker
git diff --check
```

- `go test ./tests/permission_rpc`：PASS（编译检查）。
- `./scripts/e2e.ps1 -Docker`：PASS；Permission RPC 新断言及 Project API/归档回归均通过。
- `./scripts/test.ps1 -Docker`：PASS；契约、Worker、前端状态、E2E、连接池、迁移重放、查询完整性、房间插件部署和 specialty 串行回归全部通过。
- GitHub Actions `MVP CI` 47652238961：PASS（代码提交 `34cffda`）。
- `git diff --check`：PASS。
- 本地 Docker Hub 拉取 `debian:bookworm-slim` 时遇到短暂 EOF；为执行本地全量测试，临时将已有本地 `node:24-bookworm-slim` 标记为同名基础镜像。该操作不进入仓库，GitHub CI 必须使用真实基础镜像重新构建。

## 断言映射

- archived `room.write`：拒绝。
- archived `room.invitation.accept`：拒绝。
- archived `run.start`：拒绝。
- archived `room.plugin.configure`：拒绝。
- non-archived 同名四个 action：允许，避免全局误拒绝造成假阳性。
- archived `conversation.read`：允许，确认读写动作仍按归档规则区分。
- unknown action：拒绝，确认默认拒绝保持。

## 验收映射

- 归档 Project 状态变更 action 统一拒绝：通过。
- 非归档 Project 对照允许：通过。
- 可读 action 仍允许：通过。
- 未知 action 默认拒绝：通过。
- 无契约、迁移和错误码变化：通过。
- 权限 RPC/E2E 与 Docker 全量门禁：通过。
- 代码提交 `34cffda` 的 GitHub CI：通过（run 47652238961）。

## 已知问题与风险

- `room.read` 在房间文档接口中仍被用作动作名，而后端会结合文档授权/管理者身份决定是否写入；本任务未改变该既有动作命名，也未将 `room.read` 标为归档写动作，否则会破坏归档后只读浏览。
- 本地全量测试使用临时基础镜像别名绕过了 Docker Hub EOF；最终有效性以 GitHub CI 的真实镜像构建为准。

## 需要其他 Agent 处理的事项

- COORD 已完成合并审查；当前任务 DONE，等待 v0.3.0 合并窗口。

## 下一任务建议

- 继续排查由 body 子动作复用只读 action 名称而导致的审计语义歧义；若需要让 `CheckPermission` 精确覆盖文档写入，应升级动作契约和调用方，而不是在归档门禁中误伤读路径。
