# 使用 OneOS 官方开发 Skill

从官方 Gitee 获取完整 `one-os_dev-skill`，将它放在 BigWM-SmartHome 旁边。已有副本时先检查分支及本地改动。让 Codex 加载 `skills/wanmo-app-dev/SKILL.md`，按本机客户端要求导入或指向该目录，保留同一工作副本内的 SDK、模板与工具。[OneOS 官方开发仓库](https://gitee.com/dogbro/one-os_dev-skill)

```powershell
git clone https://gitee.com/dogbro/one-os_dev-skill.git
```

本轮主机基线使用 Skill **0.5.18**、官方仓库提交 **`413c047`** 及 `sdk/snapshot.json` 所列 2026-11-25 预览快照。该版本已通过主机侧官方最小 C 模板的 ELF 构建、校验和打包。项目包最低支持的固件和最终 feature 集待真机验证。开发时使用与 SDK 指纹一致的一整套公开头、工具和目标固件能力，保留编译生成的 `.dawan.sdk` 记录。

Windows 侧按官方 `references/environment.md` 复用或准备 Python 3.11、本机 C++17、ESP-IDF 5.5.5、ESP32-P4 RV32 GCC `esp-14.2.0_20260121`、CMake、Ninja、OpenOCD 和串口依赖。激活 ESP-IDF 后运行下列命令，其中 `$sdk` 为官方开发仓库根目录。输出路径使用新目录。

```powershell
python "$sdk/skills/wanmo-app-dev/scripts/doctor.py" --project-root . --sdk-root "$sdk"
$gcc = (Get-Command riscv32-esp-elf-gcc -ErrorAction Stop).Source
python "$sdk/tools/create_app.py" .local/minimal --app smart_home_probe
python "$sdk/tools/build_elf.py" .local/minimal --out .local/package --cc "$gcc"
python "$sdk/skills/wanmo-app-dev/scripts/package_app.py" --kind elf --sdk-root "$sdk" --package .local/package --output .local/delivery
Get-FileHash -Algorithm SHA256 .local/delivery/smart_home_probe.zip
```

上述命令验证工具链，生成的 ZIP 是官方最小示例。应用工程建立后按其实际源码、包目录、SDK feature 及 ABI 构建。最终 ZIP 包含清单、预检通过的 ELF 和清单声明的内部 PNG，独立入口图标另交付。

核对已连接的设备、固件、开发安装协议及 ZIP 后，优先使用官方 OTG 安装。在支持相应设备诊断的固件上，使用安装器确认的实例 ID 执行启动、日志、退出和截图检查。以下命令是最小示例的设备流程，安装后按实际结果填写 `$installedInstance` 和已识别的 `$uart`。

```powershell
python "$sdk/tools/install_dev_package.py" .local/delivery/smart_home_probe.zip --app smart_home_probe --port auto --transport otg --report .local/install-result.json
python "$sdk/tools/verify_elf_lifecycle.py" --port "$uart" --app "$installedInstance" --cycles 3 --log .local/lifecycle.log --report .local/lifecycle.json
python "$sdk/tools/screenshot.py" --out .local/screen.png
```

用 `tools/elf_console.py` 进行交互式设备诊断。启动请求、实际首屏、触屏操作和资源释放需要各自的证据。出现构建或设备错误时保留首条错误和匹配的产物，按 Skill 流程有界复验。

官方仓库的整体再分发许可仍待确认。开发者从官方来源独立获取 Skill、SDK 和固件。公开项目只纳入原创材料及许可明确的资源。[兼容说明](https://gitee.com/dogbro/one-os_dev-skill/blob/main/docs/compatibility.md) · [第三方声明](https://gitee.com/dogbro/one-os_dev-skill/blob/main/THIRD_PARTY_NOTICES.md)
## 构建应用主体

在项目根目录使用此前配置的 `$sdk` 和 `$gcc`，输出路径使用新目录。应用地址与令牌从界面输入。

```powershell
python "$sdk/tools/build_elf.py" app --out .local/app-package --cc "$gcc"
python tools/package_icons.py .local/app-package
python "$sdk/skills/wanmo-app-dev/scripts/package_app.py" --kind elf --sdk-root "$sdk" --package .local/app-package --output .local/app-delivery
```

## 从电脑配置连接

开发版保留设备端输入，也可以在 7B 点 **从电脑配置** 并确认一次局域网配对。在安装了 Tk、`pyserial`、`cryptography` 和 `websockets` 的 Python 环境运行下列工具。使用设备识别出的实际端口。

```powershell
python tools/configure.py --sdk-root "$sdk" --port "$uart"
```

工具通过 USB 读取配对屏幕中的临时公钥，并在本地窗口输入 HA 地址及令牌。局域网消息包含加密后的配置。大万随后使用经证书校验的 HTTPS/WSS 直连 Home Assistant。该工具只用于首次配置和会话重新认证，日常读取和控制由设备直接完成。

加密实现使用 [Monocypher 4.0.3](https://monocypher.org/download/) 的原样 C 源文件。随源码与二进制分发时保留 [Monocypher 许可](../app/vendor/monocypher/LICENCE.md)。
