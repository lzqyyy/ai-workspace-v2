# 网页初始化与 Project 账号邀请

- 状态：REVIEW
- 主责：COORD（Core、Web、QA）
- CONTRACT-CHANGE-REQUEST：新增网页初始化、按 Project 签发及兑换账号邀请码。迁移 024 增加初始化记录和账号邀请码表。沿用既有会话 Cookie、Project 成员权限和脱敏审计。

首次网页初始化需将随机生成的 64 位小写十六进制 `ACCOUNT_BOOTSTRAP_KEY` 配置在 Core 的部署环境。初始操作同时创建账号和其首个 Project，成功后入口自动关闭。默认部署入口关闭，CLI 预置账号仍可使用。

Project Owner 可在项目设置中签发绑定用户名、角色和所属 Project 的账号码。有效期 72 小时，签发时返回明文，后续只保存摘要。重新签发会使旧码失效。受邀者在登录页兑换，新账号只加入发码 Project。仅受邀房间仍须单独授权。回归覆盖首次开户、只允许一次、改发、错账号、重复兑换和角色限制。
