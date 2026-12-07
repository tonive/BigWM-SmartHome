# BigWM Smart Home

[简体中文](README.md)

An open-source smart home controller for BigWM devices, connecting directly to Home Assistant over the local network. The project aims to make frequently used controls, sensor readings, and scenes available from a desktop touchscreen.

**Phase 01 integration is in progress. V0.1.0 is the target release.** A 7B passed direct HTTPS authentication with certificate validation, entity reads, and control and restoration of an isolated test helper. It also received live WSS updates and resubscribed after reopening the connection. Recovery from a Wi-Fi outage and a release package are pending. [Phase 01 progress](docs/PHASE01_REPORT.md)

This independent third-party project has no confirmed partnership with or endorsement from BigWM, Xiaomi, or Home Assistant.

## Development rationale

Existing Home Assistant phone and desktop dashboards already cover occasional use. A dedicated BigWM display may make everyday checks and common controls easier. It also takes up a device and adds setup, maintenance, and power costs. The first milestone includes direct access, a sensor reading, and control of an authorized test helper.

## Architecture and devices

Plan A connects the OneOS ELF app directly to a user-managed Home Assistant instance over the LAN. The app plans to use REST for initial state and commands, WebSocket for live updates, and low-frequency REST polling where device testing supports that fallback. Home Assistant manages integrations and automations. The runtime uses two endpoints, BigWM and Home Assistant. [REST API](https://developers.home-assistant.io/docs/api/rest/) · [WebSocket API](https://developers.home-assistant.io/docs/api/websocket/)

| Priority | Planned Home Assistant entity types |
| --- | --- |
| P0 | `light`, `switch`, `fan`, `sensor`, `binary_sensor` |
| P1 | `climate`, `cover`, `humidifier`, `vacuum`, `scene`, `script`, `input_boolean` |

Available controls will follow the capabilities of each entity. Locks, garage doors, and alarm controls are outside the V0.1.0 scope.

## Home Assistant setup

Reuse an existing Home Assistant instance or install Home Assistant Container on a supported NAS or Linux host. Home Assistant OS can run in a supported Windows PC or NAS virtual machine, or on compatible dedicated hardware. Give BigWM LAN access to the instance and prefer HTTPS/WSS with a certificate the device can verify. [Official installation guide](https://www.home-assistant.io/installation/)

For Xiaomi Home devices, install Xiaomi's integration in Home Assistant, authorize it there, and verify that HA can see and operate the entity. Region, model, and integration support determine availability. [Xiaomi Home integration](https://github.com/XiaoMi/ha_xiaomi_home)

## Planned app setup

1. Install a future verified app package on a supported BigWM board and OneOS firmware.
2. Create a Home Assistant long-lived access token using a dedicated non-admin account. Enter the address, port, and token in the app and test the connection.
3. Configure favorites and available controls. To disconnect, clear the local credential and revoke the token in the Home Assistant profile.

Plain HTTP exposes the token in transit and is planned only as an explicit trusted-LAN option restricted to private IPv4 addresses on compatible firmware. Credential persistence and clearing, board support, and resource budgets remain unverified. The plan limits monitoring to the foreground and prohibits queuing commands during a disconnect.

## Roadmap

- **00–01:** Verify the SDK workflow, then test authentication, reads, one authorized control, and reconnect on hardware.
- **02–03:** Implement configuration, P0 entities, and favorites. Design the UI against the validated platform limits.
- **04–05:** Integrate and verify the UI on hardware, then add prioritized scenes and device types.
- **06–07:** Verify stability and security, pass device and user acceptance, then publish V0.1.0.

See the [OneOS development guide](docs/ONEOS_DEVELOPMENT.md), [contributing guide](CONTRIBUTING.md), and [security policy](SECURITY.md). Original project code and documents are licensed under [MIT](LICENSE). External SDKs, firmware, and assets retain their respective terms.
