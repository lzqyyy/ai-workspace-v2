# 房间审计链诊断与 GitHub CI

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责：COORD（Core、QA）
- CONTRACT-CHANGE-REQUEST：REST 1.11.0 增加房间审计接口，迁移 019 增加诊断函数并保留布尔接口。房间记录继续脱敏，诊断使用全局链，断点标识按房间可见性返回。

## 调用与运维

有当前房间访问权的 Project Owner 可调用 `GET /api/v1/conversations/{conversation_id}/audit-events?limit=50`。响应包含当前房间与 Run 的脱敏记录，以及标记为 `global` 的链校验结果。失败原因为 `sequence_gap`、`hash_mismatch`、`head_missing`、`tail_missing` 或 `head_mismatch`。当前房间留存记录可定位时，返回 `break_at_event_id`。

迁移 019 沿用已存记录和链头，可由 Core 启动时执行。旧布尔查询 `verify_audit_chain()` 继续可用。数据库运维查询 `audit_chain_diagnostics()` 可获取内部断点序号。查询计划测试的审计样本在事务中回滚。

GitHub push 和 pull request 运行已跟踪文件的凭据模式检查、Docker 初始化和 MVP 回归。工作流只读仓库权限，扫描命中时仅打印文件路径。也可在本地执行 `./scripts/setup-dev.ps1 -Up` 和 `./scripts/test.ps1 -Docker`。

## 验证

- 隔离实例通过完整 Docker 回归，包括 P0 双人双 Agent、房间权限、审计链损坏分类、迁移重放和查询计划检查。回归清理后再次校验，审计链完整。普通 Docker E2E 在容器 IP 复用触发登录限流时可等到下一分钟重试一次。
- HTTP 验证了哈希断点 ID 在所属房间可见，在另一房间只返回失败原因。无房间权限的 Project Owner 和获准读房间的 editor 均被审计接口拒绝。
- 在本地验证 CI 的触发配置及密钥扫描。合成凭据使扫描失败，输出仅含文件路径。GitHub 托管运行待远端同步。
