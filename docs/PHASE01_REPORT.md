# Phase 01 Home Assistant 直连验证

**状态：进行中。** 7B 已通过局域网 HTTPS 直连 HA，完成真实认证、实体读取和独立测试开关的切换及恢复。WSS 实时状态推送和主动重建连接后的重新订阅也已通过。实际 Wi-Fi 中断后的自动恢复待验证。

| 检查 | 结果 |
| --- | --- |
| 电脑访问 HA | 不带认证的 `GET /api/` 收到 HTTP 401。 |
| 7B 直接访问 HA | 使用 OneOS `DAWAN_HTTP` 发送同一路径的 GET，收到 HTTP 401。 |
| 无效凭据 | 7B 用 `DAWAN_HTTP_HEADERS` 发送虚构 Bearer 值及 `Accept: application/json`。服务器返回 HTTP 401。此步骤未使用真实令牌。 |
| 7B HTTPS 和证书校验 | 本地 DNS 返回 HA 局域网地址。电脑和 7B 均使用证书域名直连 HA HTTPS，证书校验保持启用，不带令牌的 `GET /api/` 收到 HTTP 401。 |
| 构建、安装和退出 | 只读 DEV 探针经官方工具构建和预检，安装包长度与 SHA256 一致。真实认证测试通过后，7B 正常退出，日志确认 jobs 排空。 |
| 令牌输入开发验证 | 7B 已解密并确认一次性粘贴，先验证并清除虚构值，再接收用户在本地隐藏窗口粘贴的测试令牌。配对只使用经 USB 取得的临时公开信息和局域网加密消息。设备在测试完成时清除内存中的令牌。 |
| 真实认证与实体读取 | **电脑与 7B 均通过。** 7B 直接通过验证证书的 HTTPS 访问 `/api/`、`/api/config`、`/api/states`、单个传感器状态及 `/api/services`，五项均为 HTTP 200。验收只记录测试项和状态码。 |
| 电脑 WebSocket | 已通过证书校验建立 WSS，收到 `101 Switching Protocols` 和 `auth_required`。 |
| 7B WebSocket 握手 | **7B 真机通过。** 使用同一流标识打开 TLS 流及写入握手请求，校验 `101 Switching Protocols` 和 `Sec-WebSocket-Accept`，收到 HA 的 `auth_required`。发送请求后按收到的字节流推进状态。 |
| 7B WebSocket 认证与订阅 | **7B 真机通过。** 使用 `subscribe_entities` 订阅独立测试开关，取得初始状态并接收 Home Assistant 的变更推送。 |
| 7B WebSocket 连接重建 | 收到变更后，7B 主动关闭并重建 WSS，重新认证和订阅，读回与推送一致的新状态。测试脚本随后恢复辅助开关并读回确认。探针正常退出，jobs 已排空。实际 Wi-Fi 中断后的自动恢复待验证。 |
| 测试开关控制 | **7B 真机通过。** 对独立的 Home Assistant `input_boolean` 辅助元素依次读取初态、发送相反状态的服务请求、读回变化、发送恢复请求并再次读回。五步均为 HTTP 200，最终状态与初态一致。 |
| 控制请求兼容性 | 首轮多请求头 POST 在宿主提交阶段被拒绝。改用公开 `DAWAN_HTTP` 的单 Authorization 请求头和 JSON 请求体后，服务调用通过。测试结束后探针清除内存中的令牌，退出记录确认 jobs 排空。 |

使用可验证证书的 HTTPS/WSS 作为凭据测试的优先路径。临时令牌通过明文 HTTP 发送时会暴露在链路上，须由用户明确为可信测试网选择该选项。

探针源码中的测试配置、安装包、原始日志及端口信息保存在本地。
