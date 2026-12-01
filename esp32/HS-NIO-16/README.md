# HS-NIO-16 (ESP32-S3, KinCony KC868-A16 v3)

16-channel network I/O controller. The firmware is the STM32 `IO_Controller` (HS-NIO-8) ported to ESP-IDF v6 on the KinCony KC868-A16 v3. Everything is set up from a web page.

- **I/O:** 16 DI, 16 DO, 4 AI. The A16 v3 has no analog outputs.
- **Protocols:** TCP server/client, UDP server/client, HTTP URL API, MQTT, Modbus TCP, Modbus RTU (RS485), BACnet/IP. They are the same as on the STM32 version.
- **Tuya / Smart Life:** works the same way as KinCony KCS (TuyaLink over Ethernet). See below.

## Hardware (KC868-A16 v3)

| Function | Where | Notes |
|---|---|---|
| DI 1-8 / 9-16 | PCF8574 0x21 / 0x22 | I2C SDA 9, SCL 10. Optocoupler inputs, active low. Polled every 5 ms, 20 ms debounce. |
| DO 1-8 / 9-16 | PCF8574 0x24 / 0x25 | Bit low = output on. All outputs are off at power-up. |
| AI 1-4 | GPIO 4, 6, 7, 5 (ADC1) | 0-5 V terminal. Uses eFuse calibration. |
| Ethernet | W5500 | SCLK 42, MOSI 43, MISO 44, CS 15, INT 2, RST 1 |
| RS485 | UART1 TX 16 / RX 17 | MAX13487 with automatic direction (no DE pin). |
| Not used yet | 1-Wire 47/48/38, free GPIO 39/40/41, 433 MHz 8/18, DS3231 RTC, SSD1306, SD card | |

The pin map comes from the KinCony forum (tid=7614) and the ESPHome device page. It is also in `main/main.h`.

## Changes from the STM32 HS-NIO-8

- **Channels:** 16 DI and 16 DO. AO is removed.
- **Modbus:** coils 0-15, discrete inputs 0-15.
- **BACnet:** BI 1-16, BO 1-16, AI 1-4.
- **AI scaling (Analog page):** value = mV at the pin x Scale / 1000.
  - 0-5 V input: Scale 1510, unit V.
  - 4-20 mA through a 150 ohm shunt: Scale 6667, unit mA.
  - The scaled value is on Modbus input registers 8-11 (x1000) and is the BACnet AI present value.
- **DHCP** option on the Network page. The static IP stays the default.
- **MAC:** the default is the ESP32's own Ethernet MAC from eFuse, so every board is different.
- **Settings storage:** settings live in NVS flash instead of the EEPROM.

## Home automation settings

- **Wall switches (Input page, Action):**
  - **Toggle:** for a push button. The output toggles on each press.
  - **Toggle (any change):** for a normal on/off wall switch. The output toggles every time the switch is flipped, so the wall switch and the app both work and never fight each other.
- **Power-on state (Output page):** Off, On or **Last**.
  - **Last** brings back the state the output had before the power went off.
  - The states are kept in NVS under their own key (`do_state`). They are written about 3 s after the last change, so a burst of switching costs only one flash write.
  - A change made less than 3 s before the power cut is lost. A running pulse is saved as off.

## Tuya / Smart Life (TuyaLink)

This works the same way as KinCony's KCS firmware. The board connects straight to the Tuya cloud over Ethernet (MQTT over TLS, port 8883). No Tuya Wi-Fi module is needed.

1. **Create the product.** On https://platform.tuya.com, create a product and set its smart mode to **TuyaLink**. Then choose Device Development → Open Protocol → "Tuya MQTT Standard Protocol".
2. **Add these properties** under Function Definition. The codes must match exactly:

   | Code | Type | Access | I/O |
   |---|---|---|---|
   | `switch_1` … `switch_16` | bool | read/write | DO1–DO16 |
   | `input_1` … `input_16` | bool | report only | DI1–DI16 |
   | `analog_1` … `analog_4` | value, scale 2 | report only | AI value (e.g. volts) |

3. **Get the licence.** Take a licence (free test licences are available), then use Register Device. This gives you the **Product ID, Device ID and Device Secret**.
4. **Fill in the Tuya card on the Protocol page.** Enter the licence and pick the **region**. Save; the controller restarts.
   - The region must match the region of your Smart Life account. In the app: Me → Settings → Account and Security → Region.
   - Watch for spaces before or after the values. Extra spaces were a common failure on the KinCony forum.
5. **Wait for the connection.** The controller first gets the time over NTP, then connects. The Tuya card shows "connected", and a **QR code** appears. The device gets the QR code from Tuya itself, using the `tuya.device.qrcode.bind.info.get` RPC.
6. **Scan the QR code.** In the Smart Life app, tap + → Scan. The 16 switches then work from the app, and inputs and analog values show up in it.

Technical notes (from Tuya's MQTT docs and `tuya-iot-core-sdk`, checked against KinCony's `esphome-tuya-iot`):
- **Login:**
  - client ID `tuyalink_<deviceId>`
  - username `<deviceId>|signMethod=hmacSha256,timestamp=<s>,secureMode=1,accessType=1`
  - password = hex HMAC-SHA256(secret, `deviceId=..,timestamp=..,secureMode=1,accessType=1`)
  - At boot, the firmware checks the HMAC against the example in Tuya's documentation.
- **Certificate:** CA is Go Daddy Root G2. As in KinCony's firmware, the host name is not checked against the certificate.
- **Reporting:**
  - Changes are sent at once.
  - Analog values are sent every 10 s when they change.
  - Everything is sent again every 5 min.
- **Time:** without NTP (static IP: DNS = gateway, then 8.8.8.8) the controller cannot log in.

## Code layout

- **Shared with STM32, unchanged:** `http.c`, `net.c`, `cmd.c`, `modbus.c`, `mqtt.c`, `bacnet*.c`, `settings.c`, `util.c`.
- **New hardware layer:**
  - `sock.c`: the old `w5500.h` socket API on lwIP sockets, plus Ethernet start (esp_eth + espressif/w5500 driver).
  - `io.c`: PCF8574 + ADC.
  - `rs485.c`: UART1.
  - `eeprom.c`: NVS.
  - `main.c`: `app_main`, the same polled loop as the STM32 version.
  - `tuya.c`: Tuya cloud (TuyaLink), SNTP, binding QR code (SVG at `/api/tuyaqr`).
- `web/index.html` is embedded by the build (EMBED_TXTFILES), so no html2c step is needed.

## Build and flash

Run this from the ESP-IDF v6.0.1 PowerShell:

```
. C:\Espressif\tools\Microsoft.v6.0.1.PowerShell_profile.ps1
cd D:\Vijay\esp32\HS-NIO-16
idf.py build
idf.py -p COMx flash monitor
```

To flash, use the USB-C port. If it does not connect, hold S2 (GPIO0) while pressing S1 (reset).

## First start

- **Address and login:** `http://192.168.1.200/`, login **admin / Housys@123**.
- **When changes take effect:** Network and Protocol saves restart the controller. Input, Output, Analog and System saves apply at once.

## Preview the page without the board

Run `node tools/mock_server.js`, then open `http://localhost:8080`. Put `NOAUTH=1` in front of the command to skip the login.

## Not done yet

- Not tested on the board. Only the build and the web page (on the mock server) have been checked.
- Tuya has not been tested against the real cloud. Login, report and QR binding follow Tuya's docs and SDK, but have only been checked by building.
- WiFi, NTP / DS3231 time, OLED, 1-Wire sensors, 433 MHz, SD card.
- OTA firmware update from the web page.
