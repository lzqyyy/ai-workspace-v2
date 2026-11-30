# Handoff: M2-H05-20261130 缺口草稿、确认及版本

- 状态：DONE
- 主责 Agent：CORE / WEB
- 分支 / 提交：`agent/core/m2-h05-gap-version`
- 开始时间：2026-11-30（香港时间）
- 完成时间：2026-11-30（香港时间）

## 目标

按用户确认的 P1 + T1 实现 M2-T15、M2-T17，并为 M2-T16 提供确认版本引用边界。只有 Project owner 可以创建、编辑和确认缺口。保存当前可编辑草稿和不可变确认版本，重复确认未修改草稿保持幂等。

## 完成内容

- 新增 `capability_gaps` 当前草稿和 `capability_gap_versions` 不可变确认版本，采用增量迁移 011。
- 新增缺口列表、创建、更新、确认 API。Project owner 可写，Project 成员可读，归档 Project 只读。
- 更新与确认使用 `expected_draft_revision` 乐观并发控制。未修改草稿重复确认返回同一版本。
- 编辑已确认缺口后保留旧确认快照，并将当前状态恢复为草稿。再次确认生成下一版本。
- 新增缺口卡 UI、owner-only 操作控制和确认版本匹配入口。入口传递稳定的 `(gap_id, version)`，待 H08 接入匹配实体。
- 新增创建、更新、确认审计事件，并补齐 OpenAPI、数据字典、ERD 与 ADR。

## 修改文件

- `db/migrations/011_capability_gap_versions.sql`
- `api/openapi.yaml`
- `server/src/{app.cpp,core.cpp,core.hpp}`
- `frontend/{index.html,styles.css,app.js}`
- `tests/{project_api.py,frontend_state_test.js,frontend_e2e.js,validate_contracts.py}`
- `scripts/test-migrations.ps1`
- `docs/adr/ADR-0007-capability-gap-versions.md`
- `docs/adr/ADR-0002-versioning-state-machine.md`
- `docs/schema/{data-dictionary.md,erd.md}`
- `docs/plans/2026-11-30-h05-gap-version-design.md`
- `docs/plans/2026-11-30-h05-gap-version.md`
- `docs/evidence/ui-project-first.png`

## 契约变更

CONTRACT-CHANGE-REQUEST：新增 Project 能力缺口 REST 资源、增量数据库迁移和 OpenAPI schema。保持既有 API 向后兼容。

## 验证命令与结果

- `py -3 tests/validate_contracts.py`：PASS。
- `node tests/frontend_state_test.js`：PASS。
- `./scripts/test-migrations.ps1 -Docker`：PASS，11 个迁移可重放。
- `./scripts/frontend-e2e.ps1`：PASS，浏览器创建并确认 V1。
- `./scripts/test.ps1 -Docker`：PASS，包含构建、权限、API、SSE、迁移与查询完整性回归。

## 验收映射

- AC2-03：草稿与确认分离、owner-only 确认、不可变确认版本、重复确认幂等。
- AC2-09：缺口卡编辑与确认 UI。

## 已知问题与风险

- 匹配结果与候选沟通实体尚未实现。M2-T16 的旧匹配失效和既有沟通授权快照将在 M2-T24/M2-T29 的实体落地后引用本任务的 `(gap_id, confirmed_version)`。
- T2 草稿逐次修订历史按用户决定后置。

## 需要其他 Agent 处理的事项

无。

## 下一任务建议

完成 H05 后按任务依赖推进候选池与匹配结果实体。
