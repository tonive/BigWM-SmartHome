# Phase 01 Home Assistant 直连验证

**状态：进行中。** 7B 已通过局域网直连 HA HTTPS API，正向认证及设备业务尚待验证。

| 检查 | 结果 |
| --- | --- |
| 电脑访问 HA | 不带认证的 `GET /api/` 收到 HTTP 401。 |
| 7B 直接访问 HA | 使用 OneOS `DAWAN_HTTP` 发送同一路径的 GET，收到 HTTP 401。 |
| 无效凭据 | 7B 用 `DAWAN_HTTP_HEADERS` 发送虚构 Bearer 值及 `Accept: application/json`。服务器返回 HTTP 401。此步骤未使用真实令牌。 |
| 7B HTTPS 和证书校验 | 本地 DNS 返回 HA 局域网地址。电脑和 7B 均使用证书域名直连 HA HTTPS，证书校验保持启用，不带令牌的 `GET /api/` 收到 HTTP 401。 |
| 构建、安装和退出 | 只读 DEV 探针经官方工具构建和预检，安装包长度与 SHA256 一致。7B 已执行探针并正常退出，日志确认 jobs 排空。 |
| 真实认证与实体读取 | **电脑侧通过。** 用户在本地隐藏窗口输入测试令牌。通过验证证书的 HTTPS 访问 `/api/`、`/api/config`、`/api/states`、单个传感器状态及 `/api/services`，五项均为 HTTP 200。输出只保留测试项和状态码。7B 的真实认证待验证。 |
| WebSocket 与设备控制 | 电脑已通过证书校验建立 WSS，收到 `101 Switching Protocols` 和 `auth_required`。7B 的 WSS、断线恢复及获明确授权的测试实体控制待验证。 |

使用可验证证书的 HTTPS/WSS 作为凭据测试的优先路径。临时令牌通过明文 HTTP 发送时会暴露在链路上，须由用户明确为可信测试网选择该选项。

探针源码中的测试配置、安装包、原始日志及端口信息保存在本地。
