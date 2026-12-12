# OneOS SDK 能力记录

证据来自官方 Skill 0.5.18、同源公开 SDK 和一台 7B。源码基线为预览快照。这里的「官方文档」表示公开接口存在，「真机待验证」表示缺少项目业务在目标固件上的运行证据。

| 能力 | 公开证据 | 本项目结果 |
| --- | --- | --- |
| LAN、HTTP、HTTPS | `dawan_services.h`、公共 API「通用网络与协议」。GET/POST，HTTPS 验证证书，HTTP 限 RFC1918 IPv4 字面地址，单请求及响应各 64 KiB。 | 7B 已验证 HTTP，以及使用证书域名直连 HTTPS。两个不带令牌的请求均收到预期 401。应用的 HTTP 选择流程待验证。 |
| Authorization 与 Content-Type | 普通 `DAWAN_HTTP` 支持单 Authorization。多个请求头走 `DAWAN_HTTP_HEADERS` 和 `http-headers-v1`，最多 8 个头、合计 4 KiB。 | 7B 的多头 GET 使用虚构 Bearer 值及 Accept 头，收到 401。首次显式添加 Content-Type 的多头 POST 被宿主拒绝。真实认证和测试开关服务调用均通过标准 `DAWAN_HTTP` 验证。 |
| WebSocket | 官方 ELF 参考说明 `DAWAN_STREAM_OPEN` 可建立带校验的 TLS 流，应用自行实现握手、帧、心跳、重连及关闭。 | 7B 已验证证书校验、WSS 握手、真实认证、订阅快照、实时变更推送及主动重建连接后的重新订阅。打开和写入复用流标识，写入后从接收事件验证对端响应。 |
| JSON 和大列表 | jobs 返回有界字节缓冲。应用自行解析 JSON。 | 计划使用有界解析，实测 HA 响应大小。HA REST 全量状态接口不可假定支持分页，超限时评估 WebSocket 接收或按已知实体逐项读取。 |
| 定时刷新和重连 | `DAWAN_TICK`、异步 jobs、公开生命周期。 | 已验证主动重建 WSS 后重新认证、订阅和读取当前状态。实际断网、退避和控制去重待真机验证。 |
| 本地持久化 | `DAWAN_KV_GET/PUT`，按实例隔离，8 键且每值至多 8192 B。当前无键删除接口。 | 文档确认。收藏和设置的保留、更新与异常恢复待测。 |
| 凭据保存与清除 | `DAWAN_SECRET_GET/PUT` 按实例隔离。SDK 文档未保证静态加密，未提供键删除 API。 | 发布前必须验证可接受的设备保管和清除行为。验证覆盖后能否撤销本机使用、重启后状态以及 HA 端撤销。HTTPS 可主动保存两组凭据并回读核对。禁止令牌写入普通 KV。 |
| 生命周期、设备唤醒 | 官方 START/TICK/STOP 和 jobs cancel/drained、`retire_ui`。应用退出后系统不保持业务监控，保屏为可选候选能力。 | 最小示例主机构建通过。加载、正常退出和屏幕休眠/恢复待实测。 |
| 屏幕、触摸、控件、资源 | 见 [平台约束](collaboration/PLATFORM_CONSTRAINTS.md)。 | 官方基线已记录，实物板型及运行预算待核对。 |
| 配置输入或发现 | 公开 SDK 有普通 UI，另有匹配固件的可选入站 LAN 和 OTG 特性，入站 LAN 示例为明文。 | 手动地址配置为基线。长令牌输入路径待验证，禁止用明文配对通道传真实令牌。mDNS 不作为依赖。 |
| DEV 安装和调试 | 官方安装、串口生命周期及截图工具。 | 构建、预检及打包实测通过。7B DEV 安装、首屏截图、最小按钮点击、退出排空和系统首页恢复均已验证。 |

联网 ELF 须从 `DAWAN_HOST_INFO` 校验 `host-info-v1` 和 `service-environment-v1`，接受已定义环境并隔离对应配置和凭据。7B 实际返回两个协议版本均为 1，能力位包含 `http-headers-v1`、`app-scoped-storage-v1`、`input-events-v1`、`ui-scroll-v1` 和 `touch-contacts-v1`。这些位仅确认固件公布对应能力。功能端仍须验证实际请求、持久化及交互。实际能力、指纹、ABI 与目录包声明必须匹配。[官方 ELF API](https://gitee.com/dogbro/one-os_dev-skill/blob/main/docs/elf-api.md)
