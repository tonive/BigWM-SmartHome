# 在 NAS 上部署 Home Assistant

已有 HA 时可直接使用。容器部署选择官方 Home Assistant Container 镜像 `ghcr.io/home-assistant/home-assistant:stable`，把可持续备份的 NAS 目录挂载为 `/config`，设置自动重启，并参照官方指南配置网络。典型 Linux NAS Docker 配置使用主机网络，使 HA 可以使用局域网发现。HA 可以同时使用 HTTPS 证书配置。

启动后在同一局域网验证 HA Web 界面，确认大万能访问相同服务，尽量给地址分配稳定租约。NAS 支持虚拟化时也可按官方 HAOS 虚拟机要求部署。 [官方容器与 NAS 安装说明](https://www.home-assistant.io/installation/alternative/) · [大万连接说明](USER_GUIDE.md)
