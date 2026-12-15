# PLC program (Delta DVP14SS2 + DVP06AD-S)

| File | Content |
|---|---|
| `DVP14SS2_Monitoring_and_Liquid_Balancing.dvp` | Final WPLSoft project (program name `Program260507`, saved 11 Jun 2026) |
| `Ladder_Diagram_Printout.pdf` | Ladder diagram exported from WPLSoft, 4 pages, steps 0–441 |
| `Device_Comments.rcm` | Device comment table exported from WPLSoft |

Open the `.dvp` file with Delta WPLSoft (DVP-SS2 series). The walkthrough below is read from the ladder printout.

## I/O and registers

| Address | Meaning |
|---|---|
| X0 | Liquid level sensor, cathode tank (XKC-Y25-NPN) |
| X1 | Liquid level sensor, anode tank (XKC-Y25-NPN) |
| Y0 | Relay → pump, anode tank → cathode tank |
| Y1 | Relay → pump, cathode tank → anode tank |
| Y4 | Test indicator |
| DVP06AD-S CH1–CH4 (4–20 mA) | Battery voltage (0–50 V), battery current (0–100 A), solar panel voltage (0–50 V), solar panel current (0–50 A) |
| D10–D13 | Raw analog values, 800–4000 |
| D104, D114, D124, D134 (32-bit) | Scaled values ×100 (e.g. 4995 = 49.95 V) |
| D200–D203 | Copy of the four values, sent to the ESP32 |
| D70, D71, D73, D74 | Counters: send requests, successful replies, receive errors, command errors |

## Program walkthrough

| Steps | Function |
|---|---|
| 0 | `M1002` (first scan): `TO K0 K1 HFF K1` sets all four DVP06AD channels to current mode (−20 to +20 mA). |
| 10 | `M1000` (always on): `FROM K0 K6 D10 K4` reads the averaged values of CH1–CH4 into D10–D13. |
| 20 | Scaling, one block per channel: `value = ((raw − 800) × range × 100 + 1600) / 3200`, where 4 mA → 800 and 20 mA → 4000. Range factor 5000 (50 V or 50 A) or 10000 (100 A). |
| 205–235 | If a raw value is below 800 (signal under 4 mA), the scaled value is forced to 0. |
| 245 | Copy D104, D114, D124, D134 → D200–D203. |
| 266 | `M1002`: COM2 (RS-485) set to 9600 baud, 8N1, Modbus RTU (`MOV H81 D1120`, `SET M1120`, `SET M1143`), receive time-out `D1129 = K10000`. |
| 279–325 | Test rungs: timer T1 (5 s) ramps D250/D252 to generate dummy values (D250–D253). Not sent in the final program. |
| 340–405 | Every 5 s (timer T0, K50) a send request is set; `MODRW K1 K16 H0 D200 K4` writes D200–D203 to holding registers 0–3 of Modbus slave 1 (the ESP32). Completion, time-out and error flags (M1127, M1129, M1140, M1141) are reset and counted. |
| 411–441 | Liquid balancing (see below). |

### Liquid balancing (steps 411–441)

```text
X1 (anode level reached)   → SET M0 → T5 K1800 (180 s) → Y0 ON → after 180 s: RST Y0, RST M0
X0 (cathode level reached) → SET M1 → T6 K1800 (180 s) → Y1 ON → after 180 s: RST Y1, RST M1
```

Each level sensor is a non-contact switch mounted on the tank wall. When the electrolyte in one tank rises to the sensor, the PLC runs the pump that moves liquid to the other tank for a fixed 180 s, then waits for the next trigger. The sensor height sets the allowed level difference between the two tanks.

## Note found while documenting

In the channel 1 block the rounding step writes `DADD D102 K1600 D104`, and the next line divides `D102` (not the rounded value) into D104. Channel 1 is therefore truncated instead of rounded (error < 0.01 V). Channels 2–4 use the rounded register.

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
