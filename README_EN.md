# BigWM Smart Home

[简体中文](README.md)

An open-source smart home controller for BigWM devices, connecting directly to Home Assistant over the local network. The project aims to make frequently used controls, sensor readings, and scenes available from a desktop touchscreen.

**V0.1.0 is in development.** Direct HTTPS/WSS, encrypted setup, the independent test helper, and favorites have been verified on a 7B. Additional device controls and dashboard features are undergoing acceptance testing. [Test report](docs/TEST_REPORT.md)

This independent third-party project has no confirmed partnership with or endorsement from BigWM, Xiaomi, or Home Assistant.

## Development rationale

Existing Home Assistant phone and desktop dashboards already cover occasional use. A dedicated BigWM display may make everyday checks and common controls easier. It also takes up a device and adds setup, maintenance, and power costs. The first milestone includes direct access, a sensor reading, and control of an authorized test helper.

## Architecture and devices

Plan A connects the OneOS ELF app directly to a user-managed Home Assistant instance over the LAN. It uses REST for state and commands, WebSocket for live updates, and low-frequency REST polling when live updates are unavailable. Home Assistant manages integrations and automations. [Architecture](docs/ARCHITECTURE.md)

| Priority | Home Assistant entity types |
| --- | --- |
| P0 | `light`, `switch`, `fan`, `sensor`, `binary_sensor` |
| P1 | `climate`, `cover`, `humidifier`, `vacuum`, `scene`, `script`, `input_boolean` |

Available controls will follow the capabilities of each entity. Locks, garage doors, and alarm controls are outside the V0.1.0 scope.

## Home Assistant setup

Reuse an existing Home Assistant instance or install Home Assistant Container on a supported NAS or Linux host. Home Assistant OS can run in a supported Windows PC or NAS virtual machine, or on compatible dedicated hardware. Give BigWM LAN access to the instance and prefer HTTPS/WSS with a certificate the device can verify. [Official installation guide](https://www.home-assistant.io/installation/)

For Xiaomi Home devices, install Xiaomi's integration in Home Assistant, authorize it there, and verify that HA can see and operate the entity. Region, model, and integration support determine availability. [Xiaomi Home integration](https://github.com/XiaoMi/ha_xiaomi_home)

## App setup

1. Install the verified development package on a supported BigWM board and OneOS firmware. [Installation guide](docs/INSTALL_GUIDE.md)
2. Create a Home Assistant long-lived access token using a dedicated non-admin account. Enter the address, port, and token in the app and test the connection.
3. Configure favorites and available controls. To disconnect, clear the local credential and revoke the token in the Home Assistant profile.

Plain HTTP exposes the token in transit. It is restricted to private IPv4 addresses and requires confirmation for each session. HTTP tokens are session-only. For HTTPS, optionally save up to two server and token pairs in OneOS app-specific secret storage. Startup reconnects to the last successfully selected saved profile. Encryption at rest is unconfirmed. Monitoring ends when the app exits, and controls are unavailable while disconnected. [User guide](docs/USER_GUIDE.md)

## Roadmap

- **00–01:** Verify the SDK workflow, then test authentication, reads, one authorized control, and reconnect on hardware.
- **02–03:** Implement configuration, P0 entities, and favorites. Design the UI against the validated platform limits.
- **04–05:** Integrate and verify the UI on hardware, then add prioritized scenes and device types.
- **06–07:** Verify stability and security, pass device and user acceptance, then publish V0.1.0.

See the [OneOS development guide](docs/ONEOS_DEVELOPMENT.md), [contributing guide](CONTRIBUTING.md), and [security policy](SECURITY.md). Original project code and documents are licensed under [MIT](LICENSE). External SDKs, firmware, and assets retain their respective terms.
