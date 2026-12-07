# 大万 Smart Home

[English](README_EN.md)

面向大万设备的开源智能家居控制轻应用。项目计划通过局域网直接连接用户自建的 Home Assistant（HA），在桌面上显示设备状态、控制常用设备并触发场景。

**当前状态：Phase 01 联调中，目标版本 V0.1.0。** 已验证 7B 的开发安装、原生交互、正常退出和 Home Assistant HTTPS 直连，包括证书校验、真实认证、实体读取及独立测试开关的切换和恢复。实时同步、断线恢复及正式安装包仍待完成。[Phase 01 进度](docs/PHASE01_REPORT.md)

本项目为独立第三方开源项目，与大万、小米及 Home Assistant 官方没有经确认的合作或授权关系。

## 开发前判断

目标是在桌面上随手查看传感器和操作常用设备，减少打开手机的次数。已有 Home Assistant 的用户可以直接用其手机或电脑仪表盘，低频操作无需另装应用。大万的预期收益是桌面可见和触屏快捷操作，成本是设备占用、配置连接、耗电和维护。先用一个传感器和一个获授权的独立测试开关验证直连、显示和触控，再投入完整开发。

## 架构

```text
大万 OneOS ELF 轻应用  ⇄  局域网 Home Assistant  ⇄  HA 集成及设备
```

采用直连方案 A。应用计划使用 HA REST API 读取初始状态与执行控制，优先使用 WebSocket 同步变更，受限固件按真机测试结果使用低频 REST 轮询。方案只需要大万和 HA 实例，业务运行独立于开发时的 Agent。[REST API](https://developers.home-assistant.io/docs/api/rest/) · [WebSocket API](https://developers.home-assistant.io/docs/api/websocket/)

## 计划支持的设备

| 优先级 | Home Assistant 实体类型 |
| --- | --- |
| P0 | 灯光、开关和插座、风扇、传感器、二值传感器（`light`、`switch`、`fan`、`sensor`、`binary_sensor`） |
| P1 | 空调、窗帘、加湿器、扫地机、场景、脚本、输入布尔值（`climate`、`cover`、`humidifier`、`vacuum`、`scene`、`script`、`input_boolean`） |

控制项随 HA 实体的能力而变化。V0.1.0 排除门锁、车库门和报警系统等高风险控制。

## 部署 Home Assistant

已运行 HA 的用户可计划复用原实例。大万需要能从局域网访问该实例，网络隔离和防火墙规则需允许这条连接。优先使用证书可验证的 HTTPS/WSS。具体主机和端口由用户配置。[HA 官方安装指南](https://www.home-assistant.io/installation/)

| 平台 | 部署路径 |
| --- | --- |
| NAS | 使用支持的容器平台运行 Home Assistant Container，持久化 HA 配置并核对局域网可达性。支持虚拟化的 NAS 也可运行 Home Assistant OS 虚拟机。 |
| Windows PC | 在官方指南支持的虚拟化软件中运行 Home Assistant OS，为虚拟机配置局域网访问。 |
| Linux | 使用 Home Assistant Container，或在适配的裸机或虚拟机上运行 Home Assistant OS。 |

### 米家设备

按小米发布的 Xiaomi Home 集成说明在 Home Assistant 中安装集成，并在 HA 侧完成小米授权。先在 HA 核对目标设备是否出现和可操作，大万后续通过同一 HA 实体模型访问。实际覆盖范围取决于地区、型号和集成能力。[Xiaomi Home 集成](https://github.com/XiaoMi/ha_xiaomi_home)

## 安装与配置（计划）

1. 使用经验证的大万型号与 OneOS 固件，安装未来发布的开发包或正式版。
2. 在 HA 的用户资料页面创建长期访问令牌，并使用专用的非管理员账号。应用内填写 HA 地址、端口和令牌后测试连接。
3. 配置收藏和显示顺序，按实体能力使用控制项。解绑时清除大万本地凭据，并在 HA 用户资料页面撤销令牌。

HTTP 仅在兼容固件支持且用户显式选择可信局域网的私有 IPv4 地址时提供，令牌会以明文穿过该连接。真机安装方式、兼容固件、凭据保管和清除能力待验证。应用退出后暂无后台监控计划，断线期间禁止排队控制命令。

## 路线图

| 阶段 | 交付目标 |
| --- | --- |
| 00 | 环境、SDK、构建与协作基线 |
| 01 | HA 认证、状态读取、单设备控制及断线恢复真机验证 |
| 02–03 | 连接配置、P0 设备和收藏功能，以及基于平台约束的 UI 设计 |
| 04–05 | UI 集成、视觉验收，以及按优先级推进场景和更多设备类型 |
| 06–07 | 稳定性与安全回归、真机及用户最终验收、V0.1.0 正式发布 |

## 开发与贡献

构建、安装和调试使用 [OneOS 官方 Skill 指南](docs/ONEOS_DEVELOPMENT.md)。分支、提交要求及协作边界见 [贡献指南](CONTRIBUTING.md) 和 [项目开发约定](AGENTS.md)。安全问题按 [安全政策](SECURITY.md) 私下报告。

项目原创代码及文档采用 [MIT 许可](LICENSE)。独立取得的 SDK、固件和第三方资源适用各自许可。
