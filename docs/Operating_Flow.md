# Operating flow

Derived from the PLC ladder printout (`plc/Ladder_Diagram_Printout.pdf`) and the ESP32 sketch (`esp32/plc_modbus_influxdb_gateway`).

## 1. Monitoring data path

```mermaid
flowchart TD
    B[Battery and solar panel<br/>0-50 V, 0-100 A / 0-50 A] --> S[QNHV2 voltage sensors x2<br/>QNDBK1 Hall current sensors x2<br/>4-20 mA outputs]
    S --> AD[DVP06AD-S analog module<br/>4-20 mA → 800-4000]
    AD --> PLC[DVP14SS2 PLC<br/>scale to value ×100, force values below 4 mA to 0<br/>D200-D203]
    PLC -->|every 5 s: MODRW function 16<br/>RS-485, Modbus RTU, 9600 8N1| CV[RS-485 to TTL converter]
    CV -->|UART2, GPIO16/17| E[ESP32 Modbus slave ID 1<br/>holding registers 0-3]
    E -->|new values → FreeRTOS queue| T[InfluxDB task<br/>divide by 100, Wi-Fi, HTTPS]
    T --> DB[(InfluxDB Cloud<br/>measurement plc_power_monitor)]
    DB --> UI[Dashboard: voltage, current<br/>of battery and solar panel]
```

Scaling used in the PLC (per channel):

```text
value×100 = ((raw − 800) × range × 100 + 1600) / 3200      range = 50 V, 100 A or 50 A
```

| Register (ESP32 holding) | Field in InfluxDB | Quantity |
|---|---|---|
| 0 | `bat_vol_1` | Battery voltage (V) |
| 1 | `bat_cur_2` | Battery current (A) |
| 2 | `pv_vol_3` | Solar panel voltage (V) |
| 3 | `pv_cur_4` | Solar panel current (A) |

ESP32 tasks (FreeRTOS, `xTaskCreatePinnedToCore`):

| Task | Core | Priority | Job |
|---|---|---|---|
| `modbusTask` | 1 | 3 | Calls `mb.task()` every 1 ms, detects changed registers, pushes a packet to a 20-slot queue |
| `influxTask` | 0 | 1 | Waits on the queue, reconnects Wi-Fi if needed, writes one point to InfluxDB |

## 2. Liquid balancing

```mermaid
flowchart TD
    A([PLC RUN]) --> C{X1: anode level<br/>sensor triggered?}
    C -- yes --> P0["SET M0, start T5 (180 s)<br/>Y0 ON: pump anode → cathode"]
    P0 --> W0{T5 done?}
    W0 -- yes --> R0[RST Y0, RST M0]
    C -- no --> D{X0: cathode level<br/>sensor triggered?}
    D -- yes --> P1["SET M1, start T6 (180 s)<br/>Y1 ON: pump cathode → anode"]
    P1 --> W1{T6 done?}
    W1 -- yes --> R1[RST Y1, RST M1]
    R0 --> C
    R1 --> C
    D -- no --> C
```

In the ladder both branches are independent rungs scanned every cycle; the chart shows them in sequence only for readability.

![Concept](images/slide_liquid_balancing_concept.png)

## Abbreviations

| Term | Meaning |
|---|---|
| PLC | Programmable logic controller |
| RTU | Remote Terminal Unit (Modbus binary framing) |
| RS-485 | Differential serial bus standard (Recommended Standard 485) |
| TTL | Transistor-transistor logic (3.3 V / 5 V serial levels) |
| HTTPS | Hypertext Transfer Protocol Secure |
| X / Y / M / D / T / K / H | Delta PLC input / output / auxiliary relay / data register / timer / decimal constant / hexadecimal constant |
| MODRW | Delta Modbus read/write instruction (function 16 = write multiple registers) |
| CH | Analog input channel |
