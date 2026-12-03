# 文档逐行审阅与统计

- 状态：REVIEW
- CONTRACT-CHANGE-REQUEST：工作区快照的旧提案可附带 `base_content`，授权统计返回新增计数字段和限长列表。原有出入参与权限适用。
- 验证入口为 `node tests/frontend_state_test.js` 和 `python tests/document_review.py`。后者通过 `BASE_URL` 指向隔离 Core。
- C++ Docker 构建、前端状态测试、REST 契约校验和隔离 Core 文档回归均通过。回归覆盖超出最近 50 个版本的基准文档、过期提案冲突和逐成员统计授权及撤销。
