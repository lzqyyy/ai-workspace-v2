# H05 缺口草稿、确认及版本设计

## 已确认范围

采用 P1 + T1。Project owner 独占缺口创建、编辑和确认权限，Project 成员可以读取。一个缺口保留一份当前可编辑草稿，确认时复制为不可变版本。草稿修改不会覆盖最近一次确认内容，未发生修改的重复确认返回同一版本。T2 的草稿逐次修订历史后置。

## 数据与状态

`capability_gaps` 保存当前草稿、`draft_revision`、最近确认版本及其对应的草稿 revision。`capability_gap_versions` 以 `(gap_id, version)` 唯一保存确认快照和确认人。API 的 `state` 由两个 revision 推导为 `draft` 或 `confirmed`。匹配和候选沟通后续只引用 `(gap_id, version)`，因此新的确认不会改变旧确认快照。

缺口最小字段为能力、关联交付、时间、优先级和验收标准。能力与验收标准必填，其余字段允许空值。优先级固定为 `low / medium / high / critical`。归档 Project 保持可读并拒绝写入。

## 接口与 UI

新增 Project 下缺口集合的读取和创建、单张缺口的更新与确认。写接口只允许 owner，读取沿用 Project membership。确认、创建和编辑写入脱敏审计，元数据只包含 revision/version。

Project 设置页增加缺口卡区域。owner 可新建、编辑和确认，editor/viewer 只读。确认后展示确认版本。匹配入口只携带确认版本，待匹配模块接入后启用。

## 失败与验证

未知字段、空必填字段、非法优先级、错误 UUID 返回 400。非成员读取及非 owner 写入返回 403。归档项目写入返回 409。并发更新通过 `draft_revision` 乐观锁返回 409，避免覆盖另一页面的新草稿。接口 E2E 验证权限、幂等确认、确认快照不可变和归档保护，前端状态检查覆盖按钮权限和刷新恢复。
