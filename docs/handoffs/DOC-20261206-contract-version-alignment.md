# Handoff: DOC-20261206 契约版本与当前事实对齐

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责 Agent：COORD/DOC
- 分支 / 提交：agent/core/m2-h05-gap-version / 424f0b1
- 开始时间：2026-12-06
- 完成时间：2026-12-07（最终 COORD 收口）

## 目标

修复冻结契约索引、SSE 契约版本和 AGENTS 当前事实基线，并增加自动化版本与 SSE 事件一致性断言，防止后续再次漂移。

## 完成内容

- 将契约索引统一为 `OpenAPI 1.16.0 / Proto 1.5.0 / SSE V1.2.0`。
- 契约索引补充 `1.14.0`、`1.15.0`、`1.16.0` 的兼容变化，并说明 Proto 1.4.0/1.5.0 与 SSE V1.1.0/V1.2.0 的增量关系。
- SSE 文档从 V1.1.0 升至 V1.2.0，记录 `room.workspace.changed` 与 `chat.message.created`；明确这仅为契约文档的兼容增量，envelope 的 `schema_version` 仍为 `1.0`。
- AGENTS 从 `agent_contract 1.1.0` 升至 `1.2.0`，更新候选范围、已实现/未实现、权限语义、7 个 RPC 和迁移 001-025 基线；架构红线未改动。
- `tests/validate_contracts.py` 新增 OpenAPI/Proto/SSE 与索引版本一致性检查，并从 C++/Worker 事件字面量及 OpenAPI 事件枚举校验 SSE 文档定义。
- 任务看板最初新增本任务的 `REVIEW` 记录；最终 COORD 收口为 `DONE`，`main` 未修改、未合并。

## 修改文件

- `AGENTS.md`
- `docs/TASK_BOARD.md`
- `docs/contracts/README.md`
- `docs/contracts/sse-events.md`
- `tests/validate_contracts.py`
- `docs/handoffs/DOC-20261206-contract-version-alignment.md`

## 契约变更

- 兼容：SSE 契约文档 `V1.1.0 -> V1.2.0`，仅累计新增两个 Conversation 事件，未改变 event envelope、`schema_version=1.0`、游标、心跳、回放、Run SSE 或状态机。
- 无 REST/Proto 语义、数据库迁移或业务代码变更。
- 版本索引仅对齐已存在的 OpenAPI 1.16.0 与 Proto 1.5.0 事实。

## 验证命令与结果

```powershell
python tests/validate_contracts.py
```

```text
contract validation: PASS
Contract versions: OpenAPI 1.16.0; Proto 1.5.0; SSE V1.2.0
OpenAPI operations: 48; RPCs: 7; Run SSE events: 5; Conversation SSE events: 3
```

```powershell
python -m py_compile tests/validate_contracts.py
```

结果：PASS。

```powershell
./scripts/test-contracts.ps1 -Docker
```

结果：本地构建在 `apt-get update` 的 `archive.ubuntu.com noble/universe` 重试约 278 秒后人工中止，未进入契约检查；这是当前网络/镜像源问题。等价本地契约校验和 Python 编译已通过。

GitHub Actions `MVP CI` run [47636078640](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47636078640)：

```text
head_sha: 5ae45362935efcf67a9d24b8cde3db4155991809
conclusion: success
duration: 5m22s
```

凭据扫描、Docker stack 构建/启动、Docker 回归与停止均通过。

## 验收映射

- OpenAPI、Proto、SSE 文件版本与 `docs/contracts/README.md` 一致：通过。
- C++/Worker 产生的事件与 SSE 契约标题定义一致：通过；新增事件若未进入常量或文档会使契约测试失败。
- AGENTS 当前候选、范围、实现状态、权限和迁移基线更新：通过。
- 架构红线、REST/Proto 语义、数据库迁移与业务代码未变：通过。
- GitHub CI：通过（run 47636078640，success）。

## 已知问题与风险

- 本地 Docker 契约镜像构建受 Ubuntu 软件源重试阻塞；同一契约与 Docker 门禁已由 GitHub CI run 47636078640 通过。
- SSE 文档版本为 V1.2.0，但 ConversationEvent `schema_version` 保持 `1.0`，两者含义不同且在文档中已明确。
- AGENTS 的扩展项在最终收口中标记为 `PASS / MERGE-READY`，仍未声称已合并或已发布。

## 需要其他 Agent 处理的事项

- 无；COORD 已完成最终审查，未修改或合并 `main`。

## 下一任务建议

- 合并前确认 CI 的 Docker 契约检查、protobuf 编译和敏感信息扫描全部通过；合并后再更新候选状态。
