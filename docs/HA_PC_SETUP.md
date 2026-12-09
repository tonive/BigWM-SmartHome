# 在 PC 或 Linux 上部署 Home Assistant

Windows 使用官方列出的虚拟化软件导入 Home Assistant OS 对应镜像，并按指南启用桥接网络，让虚拟机获得局域网可达地址。HA 的 Web 界面可用后，分别在电脑和大万上验证连接。 [Windows 安装说明](https://www.home-assistant.io/installation/windows/)

Linux 可用 KVM 等官方列出的虚拟化路径运行 HAOS，也可以使用 Docker 运行 Home Assistant Container。容器需持久化 `/config` 并按官方指南配置网络。已有运行实例可直接配置，不需重新部署。 [Linux 安装说明](https://www.home-assistant.io/installation/linux/) · [大万连接说明](USER_GUIDE.md)
