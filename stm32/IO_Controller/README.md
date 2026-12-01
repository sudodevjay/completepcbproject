# IO_Controller (HS-NIO-8)

Network I/O controller on the BarrierController / QR_Scanner PCB:
STM32F401RET6 + W5500, pure CMSIS (no HAL). Everything is set up from a web page.

- **I/O:** 8 DI, 4 DO, 4 AI, 4 AO
- **Protocols:** TCP server/client, UDP server/client, HTTP URL API, MQTT, Modbus TCP, Modbus RTU (RS485), BACnet/IP

## Pins

| Function | Pin | Notes |
|---|---|---|
| DO1 / relay R1 | PA12 | on the board |
| DO2 / relay R2 | PA11 | on the board |
| DO3, DO4 | PB8, PB9 | new |
| DI1 | PA1 | on the board, pull-up, active low |
| DI2..DI5 | PB12, PB13, PB14, PB15 | new, pull-up, active low |
| DI6..DI8 | PC10, PC11, PC12 | new, pull-up, active low |
| AI1..AI4 | PC0, PC1, PC2, PC3 | new, ADC1 IN10..13, 0..3.3 V at the pin (divider for 0..10 V) |
| AO1..AO4 | PA6, PA7, PB0, PB1 | new, TIM3 PWM 10 kHz (RC filter + op-amp for 0..10 V) |
| RS485 TX / RX | PC6 / PC7 | on the board (USART6) |
| RS485 DE/RE | PC8 | new |
| W5500 SPI1 + CS | PB3 / PB4 / PB5, PB6 | on the board |
| EEPROM I2C3 | PC9 (SDA), PA8 (SCL) | on the board, AT24C128 |
| LED | PD2 | 1 Hz = OK, 4 Hz = no W5500, steady = cable out |

Free pins: PA0, PA2..PA5, PA9, PA10, PA15, PB2, PB7, PB10, PC4, PC5, PC13.

## First start

- **Default address:** `http://192.168.1.200/`, login **admin / Housys@123**.
- **Settings storage:** settings are kept in the AT24C128 EEPROM.
- **When changes take effect:**
  - Network and Protocol saves restart the controller.
  - Input, Output and System saves apply at once.

## Protocols

### String commands

The same commands work over TCP, UDP, RS485, MQTT and the HTTP URL API. Full list in `Core/Inc/cmd.h`.

- `DO1=1`, `DO1=0`, `DO1=T` (toggle), `DO1=P500` (500 ms pulse)
- `DO?`, `DI?`, `AI?`, `AO1=500`, `STATUS?`, `PING`
- **Events:** the controller sends `DI3=1` / `DO2=0` by itself when something changes.

### Service details

| Service | Default | Details |
|---|---|---|
| TCP server | port 4196 | |
| HTTP URL API | `http://<ip>/cmd?s=<secret>&c=DO1=1` | |
| MQTT | broker by IP, no DNS | commands on the command topic; JSON state (retained) on the state topic |
| Modbus TCP | port 502 | coils 0-3 = DO, discrete inputs 0-7 = DI, input registers 0-3 = AI raw / 4-7 = AI mV, holding registers 0-3 = AO 0..1000 |
| Modbus RTU | RS485, same map | |
| BACnet/IP | UDP Server, protocol "BACnet/IP", port 47808 | Device, AI 1-4, AO 1-4, BI 1-8, BO 1-4; core taken from the tested `D:\Bacnet\BMSController` |

## Build

- **STM32CubeIDE:** open the project and press Build. The output is `Debug/IO_Controller.elf`.
- **Command line:** the arm-none-eabi-gcc command is the one used for BarrierController.

### Changing the web page

1. Edit `web/index.html`.
2. Run `python tools/html2c.py` to regenerate `Core/Src/webpage.c`.
3. Build again.

### Preview the page without the board

- `node tools/mock_server.js`, then open `http://localhost:8080`.
- Add `NOAUTH=1` in front of the command to skip the login.

## Testing on the PC (simulator)

The firmware modules run unchanged on Windows; `sim/` stands in for the hardware:
- the W5500 becomes sockets on 127.0.0.1 only (port 80 → 8080, 502 → 1502)
- the EEPROM becomes a file
- the pins become registers in RAM

```
python sim/build_sim.py        # needs: pip install ziglang
python sim/test_all.py         # 88 checks across the web API, protocols and pins
```

The 88 checks cover:
- login and settings validation
- TCP server and TCP client
- UDP server (String and BACnet/IP) and UDP client
- MQTT (against a small broker)
- Modbus TCP
- RS485 Modbus-RTU and String
- HTTP URL API
- input actions
- persistence over a restart, password change and factory reset

The pins are checked on the simulated GPIO and TIM3 registers.

To try the page by hand, run `build/sim/io_sim.exe` and open `http://127.0.0.1:8080/`.

The register-level drivers are not covered by the simulator: `w5500.c`, `eeprom.c`, `i2c3.c`, `spi1.c` and the clock setup in `main.c`. They need the board, but they are the same as in BarrierController and BMSController.

## Not done yet

- BACnet MS/TP on RS485
- DHCP and DNS (static IP only, MQTT broker by IP)
- Board clock / NTP
- AO values are not kept over a restart
