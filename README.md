# Delta PLC + ESP32: Battery IoT Monitoring and Electrolyte Level Balancing

Internet of Things (IoT) control and remote-monitoring system for a **2.4 kW circulating (vanadium redox flow) battery** and its solar panel. A Delta programmable logic controller (PLC) reads voltage and current sensors, keeps the electrolyte levels of the two tanks balanced with two pumps, and sends the measurements over Modbus Remote Terminal Unit (RTU) to an ESP32 gateway that pushes them to an InfluxDB Cloud dashboard in real time.

![Liquid balancing bench test](media/liquid_balancing_test.gif)

*Bench test of the level sensor and pump loop with water (4× speed). Full clip: [`media/liquid_balancing_test_preview.mp4`](media/liquid_balancing_test_preview.mp4).*

## What it does

- **Remote monitoring.** Battery voltage (0–50 V) and current (0–100 A), solar panel voltage (0–50 V) and current (0–50 A) are measured by 4–20 mA Hall-effect transducers, digitised by a DVP06AD-S module, scaled in the PLC and sent every 5 s to the ESP32, which writes them to InfluxDB Cloud over Hypertext Transfer Protocol Secure (HTTPS).
- **Electrolyte level balancing.** A non-contact level sensor on each tank (anode and cathode) tells the PLC when one side rises too far. The PLC then runs the pump that moves electrolyte back to the other tank for 180 s. The sensors are placed so that pumping starts when the level difference exceeds about 15 % of the tank height, which keeps the two tanks within 15 % of each other.
- **Industrial parts.** The task asked for industrial-standard hardware (Delta DVP series) instead of an Arduino-only system; the ESP32 is used only as the cloud gateway.

![Data flow](docs/images/slide_data_flow.png)

*The Grafana logo on this slide was an early plan; the final system uses the InfluxDB Cloud dashboard.*

| Battery | Control cabinet (final) | Cloud dashboard |
|---|---|---|
| ![](docs/images/circulating_battery_2.4kW.jpg) | ![](docs/images/control_cabinet_final.jpg) | ![](docs/images/influxdb_dashboard.png) |

*The dashboard screenshot is from the cloud-link test on 15 May 2026, fed with random values by `esp32/test_influxdb_synthetic`, not with live battery data.*

## More figures

| Targets: battery and solar panel | Signal scaling in the PLC |
|---|---|
| ![](docs/images/slide_targets_battery_solar.png) | ![](docs/images/slide_signal_scaling.png) |

| Cabinet before rewiring | Cabinet installed on site | Solar inverter-charger on site |
|---|---|---|
| ![](docs/images/control_cabinet_before.jpg) | ![](docs/images/control_cabinet_installed.jpg) | ![](docs/images/solar_charger_site.jpg) |

## Hardware

| Part | Qty | Function |
|---|---|---|
| Delta DVP14SS2 (DVP14SS211T) PLC | 1 | Main controller, Modbus RTU master on COM2 (RS-485) |
| Delta DVP06AD-S analog input module | 1 | 4 channels, 4–20 mA → 800–4000 |
| QNHV2 Hall voltage transducer, 0–50 V / 4–20 mA | 2 | Battery and solar panel voltage |
| QNDBK1-21 Hall current transducer, 100 A and 50 A / 4–20 mA | 2 | Battery and solar panel current |
| XKC-Y25-NPN non-contact level sensor, 24 V | 2 | Anode and cathode tank level |
| 24 V relay + 24 V pump | 2 + 2 | Electrolyte transfer between tanks |
| RS-485 to transistor-transistor logic (TTL) serial converter (MAX3485) | 1 | PLC COM2 ↔ ESP32 UART2 |
| ESP32 board with external antenna | 1 | Modbus RTU slave + Wi-Fi gateway to InfluxDB |
| 24 V and 12 V direct current (DC) power supplies | 1 + 1 | PLC, sensors and pumps; ESP32 |
| Volterion vanadiumSTACK 916 (16 cells, 24 V nominal, 2.4 kW) | 1 | Battery being monitored |

Wiring: [`docs/Installing_Manual.pdf`](docs/Installing_Manual.pdf).

## Repository layout

```text
plc/
  DVP14SS2_Monitoring_and_Liquid_Balancing.dvp   WPLSoft project (final, 11 Jun 2026)
  Ladder_Diagram_Printout.pdf                     ladder exported from WPLSoft
  README.md                                       I/O map and rung-by-rung walkthrough
esp32/
  plc_modbus_influxdb_gateway/   final gateway: Modbus RTU slave → FreeRTOS queue → InfluxDB
  test_influxdb_synthetic/       earlier test: random data → InfluxDB, alarm fields above 20 % over range
docs/
  Operating_Flow.md              Mermaid flowcharts from the PLC and ESP32 code
  Installing_Manual.pdf          terminal-level wiring of every device
  images/
media/
  liquid_balancing_test.gif, liquid_balancing_test_preview.mp4
```

## How it works

Details and flowcharts: [`docs/Operating_Flow.md`](docs/Operating_Flow.md). PLC walkthrough: [`plc/README.md`](plc/README.md).

1. **PLC scan.** Read CH1–CH4 (`FROM K0 K6 D10 K4`), convert `(raw − 800) × range / 3200` with ×100 fixed point, force values under 4 mA to 0, copy to D200–D203.
2. **Modbus.** Every 5 s the PLC writes D200–D203 to holding registers 0–3 of the ESP32 (`MODRW K1 K16 H0 D200 K4`, 9600 baud, 8N1).
3. **Gateway.** On the ESP32 a high-priority task serves Modbus and queues changed values; a second task divides by 100 and writes one InfluxDB point (`bat_vol_1`, `bat_cur_2`, `pv_vol_3`, `pv_cur_4`).
4. **Balancing.** `X1` (anode high) → pump `Y0` for 180 s; `X0` (cathode high) → pump `Y1` for 180 s.

## Build and run

- **PLC:** open the `.dvp` in Delta WPLSoft, download to a DVP14SS2 with a DVP06AD-S on the right-side bus.
- **ESP32:** Arduino IDE with the ESP32 core and the libraries `InfluxDbClient` and `modbus-esp8266` (`ModbusRTU.h`). Edit `secrets.h` with your own Wi-Fi and InfluxDB values (template: `secrets.h.example`), then upload.

## Notes

- `secrets.h` keeps the original project credentials for reference. The Wi-Fi password was changed and the InfluxDB token was revoked after the project ended, so they no longer work.
- One gateway comment said the PLC writes from `D250`; the final ladder writes from `D200`, so the comment was corrected while translating.
- An IoT module (BL102W) and a Grafana dashboard were considered during planning but not used; InfluxDB Cloud provides the dashboard.
- The PLC program still contains test rungs (dummy ramp in D250–D253, indicator Y4) that do not affect the transmitted data.

## Author

Xuan-Duong Cao, Taiwan Experience Education Program (TEEP) intern, Advanced Materials Research Group (AMRG), Department of Biomechatronics Engineering, National Taiwan University (NTU), January–June 2026. Advisor: Prof. Hsun-Yi Chen.
