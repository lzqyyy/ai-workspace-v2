# 房间插件清单与成员授权

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责：COORD（Core、Web、QA）
- CONTRACT-CHANGE-REQUEST：REST 1.10.0 增加原生处理器绑定、按成员的插件授权与调用。迁移 018 继承文档统计成员授权，移除无指定成员的速览授权。

## 使用

把清单放入部署镜像的 `room_plugins/<id>/plugin.json`，目录名与清单 ID 一致。可绑定 `room-digest` 或 `doc-stats`，权限均为 `room.read`。例如：

```json
{"id":"pilot-digest","name":"试点房间速览","version":"1.0.0","handler":"room-digest","permission":"room.read"}
```

新 Core 启动后读取清单。项目 Owner 安装及启用插件，房间管理者在「房间协作 → 房间插件授权」选择具体成员。授权会随撤销邀请和项目成员移除清理。处理器绑定随安装固定，更换处理器需使用新插件 ID。

## 验证

- 新 Core Docker 构建、REST 契约、前端语法与状态检查通过。
- 旧版会接受缺少成员的速览授权请求。新版拒绝该请求，并验证有效清单发现、未知处理器过滤、独立插件授权、停用、撤权和撤回邀请。
- 在旧库验证文档统计成员授权迁移、全房间速览默认拒绝。重新执行迁移后，已撤销的文档统计授权未恢复。
- 空库初始化以及房间插件、文档审阅和房间权限回归通过。
