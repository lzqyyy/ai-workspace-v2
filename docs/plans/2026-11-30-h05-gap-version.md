# H05 Capability Gap Version Implementation Plan

> **For Claude:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task.

**Goal:** 实现 owner-only 缺口草稿、不可变确认版本和可刷新恢复的缺口卡 UI。

**Architecture:** C++ Core 继续作为唯一业务写入方，通过 PostgreSQL 增量迁移保存当前草稿和确认快照。原生前端调用 Project 子资源接口，不引入依赖。后续匹配通过 `(gap_id, confirmed_version)` 引用本任务产物。

**Tech Stack:** C++20、Drogon、PostgreSQL、OpenAPI 3.1、原生 HTML/CSS/JavaScript、Python E2E。

---

### Task 1: 契约和数据库

**Files:**
- Create: `db/migrations/011_capability_gap_versions.sql`
- Create: `docs/adr/ADR-0007-capability-gap-versions.md`
- Modify: `api/openapi.yaml`
- Modify: `docs/schema/data-dictionary.md`
- Test: `tests/validate_contracts.py`

1. 先新增迁移和契约断言并运行契约测试，确认因文件或路径缺失失败。
2. 增加只增、可重放的两张表及索引。
3. 定义缺口读取、创建、更新、确认的请求与响应 schema。
4. 运行 `./scripts/test-contracts.ps1`。

### Task 2: Core 接口

**Files:**
- Modify: `tests/project_api.py`
- Modify: `server/src/core.hpp`
- Modify: `server/src/core.cpp`
- Modify: `server/src/app.cpp`

1. 先写 owner 创建/更新/确认、editor 写入拒绝、确认幂等和版本不变的 E2E。
2. 运行 Project API E2E，确认新增路径以 404 失败。
3. 最小实现读取、创建、乐观锁更新和事务确认。
4. 运行 Project API E2E，确认新增用例通过。

### Task 3: 缺口卡 UI

**Files:**
- Modify: `frontend/index.html`
- Modify: `frontend/styles.css`
- Modify: `frontend/app.js`
- Modify: `tests/frontend_state_test.js`

1. 先写前端源码状态断言，确认缺口 UI 与调用不存在。
2. 增加 Project 设置页缺口卡、owner 编辑/确认和只读状态。
3. 运行 `node tests/frontend_state_test.js`。

### Task 4: 收口

**Files:**
- Modify: `docs/TASK_BOARD.md`
- Modify: `docs/handoffs/M2-H05-20261130-gap-version.md`

1. 运行迁移重放、契约、构建、Project API、前端状态和完整回归。
2. 检查 `git diff --check`、变更范围和敏感信息。
3. 更新交接与任务状态，提交并同步分支。
