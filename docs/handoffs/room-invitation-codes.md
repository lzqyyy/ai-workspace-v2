# Project 共享、房间邀请码与试点账号

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责：COORD（Core、Web、QA）
- CONTRACT-CHANGE-REQUEST：REST 1.12.0 增加受邀房间邀请码签发与兑换。迁移 020 保存待兑换摘要。Core 命令行支持预置试点账号。

## 使用

- 新建会话可选「Project 内公开（所有项目成员）」或「仅受邀成员」。可见范围和权限继续由现有 Project 角色与房间检查确定。
- 房间管理者在私密会话的「房间协作 → 房间成员与邀请」选择已有 Project 成员并生成邀请码。签发者可复制本次明文，受邀者在同一 Project 的「房间邀请与插件」登录后兑换。验证码有效期 72 小时，重新签发使旧码失效。直接的站内邀请仍可使用。
- 部署运维从 Core 容器执行 `--provision-user`，经标准输入传入紧凑 JSON。新账号使用既有登录入口。项目入组仍需单独进行。完整命令见 [运维说明](../runbook/A14-operations.md)。

## 验证

- 隔离 Docker 实例通过 Core、Worker 构建及迁移 020 重放，审计链通过校验。REST 契约和前端状态检查通过。
- 房间回归覆盖 Project 内共享、拒绝全局公开模式、签发、撤销、换码、错账号和重复兑换。普通邀请和双人双 Agent 回归通过。
- 运维命令通过真实登录验证，新账号初始项目为空。并发创建同名账号仅成功一次，密码未出现在命令输出中。额外验证邀请码过期、并发仅一次兑换和审计脱敏。
