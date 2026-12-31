# Panel of the JK BMSs in the ESP32

A read only page, served by the ESP32 itself, with all the BMSs of the sniffer: current, voltage, SOC, alarms, every
cell with its extra resistance, the last minutes as a chart and the [recorded incidents](../jk_rs485_bms/README.md).
No Home Assistant, no Internet. In English or Spanish, for phone and computer.

![The panel, with simulated data](panel.png)

```yaml
external_components:
  - source: github://txubelaxu/esphome-jk-bms@main
    components: [jk_rs485_sniffer, jk_rs485_bms, jk_rs485_web]

jk_rs485_web:
  # port: 80
```

Then open `http://<address of the ESP32>/jk`.

- **It never writes to the BMSs, and never asks them anything**: it shows what has already been read.
- The data are prepared only while somebody has the page open.
- It has no password of its own: whoever is in your network can see it. It uses the server of `web_server`, if you
  have it, with its port and its password (not tested together yet).
- The incidents appear when `last_incident` is configured, and the extra resistance when it has been measured.
- With `battery_resistance` configured, each BMS shows the resistance of its bank, or the jumps measured so far (`R 3/5`) while there is no value.
- ESP32 only. It takes about 30 kB of flash with the web server.
- `panel.html` also works alone: open it from your disk and drop a log with incidents on it.
