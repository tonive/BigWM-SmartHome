# Home Assistant 接口

| 用途 | 调用 |
| --- | --- |
| REST 目录与状态 | `GET /api/states`、`GET /api/states/{entity_id}` |
| 实时状态 | 在 `/api/websocket` 认证后发送 `subscribe_entities`。订阅已知实体并处理快照、状态增量和心跳 |
| 房间映射 | `config/entity_registry/list_for_display`、`config/device_registry/list`、`config/area_registry/list` |
| 功能操作 | `POST /api/services/{domain}/{service}`，请求明确指定实体 ID 和所选参数 |
| 回读 | 再读该实体。比较实际状态、参数或 HA 触发记录 |

命令包括开关、灯光参数、风扇档位和摇头、空调模式及温度和风速、窗帘、加湿目标、扫地机、场景及脚本。空调冷热范围同时提交 `target_temp_low` 与 `target_temp_high`。脚本以运行状态或触发时间确认启动。成员动作及脚本执行结果由 HA 自身记录。

所有运行时认证使用 Home Assistant Bearer 令牌。HTTP 会话只使用 REST，且仅在可信局域网的 RFC1918 IPv4 地址上经本次确认后启用。HTTPS/WSS 使用设备正常证书校验。 [REST API](https://contributors.home-assistant.io/core/internals/rest-api/) · [WebSocket API](https://contributors.home-assistant.io/core/internals/websocket-api/)
