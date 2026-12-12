# 米家设备接入

1. 在 Home Assistant 安装小米发布的 Xiaomi Home 集成，按其当前说明选择安装方式。
2. 在 HA 集成页面完成账号授权、地区选择和设备导入，核对实际设备型号和实体是否出现。
3. 在 HA 先检查传感器和可用操作，再到大万刷新列表。大万使用 HA 实体提供的能力。 [Xiaomi Home 官方集成](https://github.com/XiaoMi/ha_xiaomi_home)

## 在 7B 查看和控制

家庭总览默认列出已载入、未隐藏的支持类型。点「米家」可查看 HA 实体注册表中标记为 Xiaomi Home、Xiaomi Miot 或 Xiaomi Miio 的实体。来源按集成识别，多账号或多家庭共用一个 HA 时会一起显示。实体数可能多于实际设备数。

在「米家」中可以点击「全部类型」选择灯光等类型，也可以用「搜索」缩小范围。点「房间」按 HA 区域浏览所有来源，点「全部设备」清除筛选。点卡片名称看详情，点可操作的状态按钮打开控制页，核对对象与动作后再确认。场景和脚本仍需先收藏。

来源信息依赖 WSS 注册表。仅 HTTP、权限不足、其他集成、缓存已满或未加载实体均可能影响结果。请先在 HA 检查设备、房间及实体是否已启用，再查看「全部设备」。当前最多缓存 512 个支持的实体。普通 HTTP 请求和响应各限 64 KiB。HTTPS 模式下，列表读取失败时可改用 WSS get_states，单帧连同帧头最多 768 KiB。超限时暂停控制，避免只显示半份新列表。

参考 [HA 实体注册表](https://github.com/home-assistant/core/blob/dev/homeassistant/helpers/entity_registry.py)、[Xiaomi Home](https://github.com/XiaoMi/ha_xiaomi_home)、[Xiaomi Miot](https://github.com/al-one/hass-xiaomi-miot) 和 [Xiaomi Miio](https://github.com/home-assistant/core/tree/dev/homeassistant/components/xiaomi_miio)。
