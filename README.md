# esphome-jk-bms

![JK RS485](https://github.com/txubelaxu/esphome-jk-bms/actions/workflows/rs485.yaml/badge.svg?branch=main)
![Examples](https://github.com/txubelaxu/esphome-jk-bms/actions/workflows/examples.yaml/badge.svg?branch=main)
![GitHub stars](https://img.shields.io/github/stars/txubelaxu/esphome-jk-bms)
![GitHub forks](https://img.shields.io/github/forks/txubelaxu/esphome-jk-bms)
![GitHub watchers](https://img.shields.io/github/watchers/txubelaxu/esphome-jk-bms)
[!["Buy Me A Coffee"](https://img.shields.io/badge/buy%20me%20a%20coffee-donate-yellow.svg)](https://www.buymeacoffee.com/txubelaxu)


ESPHome components to monitor and control Jikong Battery Management Systems (JK-BMS) with an ESP32, over RS-485, Bluetooth (BLE) or UART-TTL.

- **[RS-485](#rs-485-all-your-jk-pb-with-one-esp32)**: all your JK-PB with one ESP32. The Bluetooth of the BMSs stays free for the phone.
- **[Bluetooth or UART](#bluetooth-ble-or-uart)**: other JK models.

## RS-485: all your JK-PB with one ESP32

![The panel, with simulated data](components/jk_rs485_web/panel.png)

*The panel that the ESP32 serves, with simulated data.*

### Find problems before they stop you

- **[Badly connected cells](components/jk_rs485_bms/README.md#is-a-cell-badly-connected)**: how much more resistance each cell shows than the others, in mΩ, measured in normal use. It points to the nut or busbar to check.
- **[A bank that gets worse](components/jk_rs485_bms/README.md#is-a-bank-getting-worse)**: the internal resistance of each bank, in mΩ, measured each time that the current jumps. The BMS does not give it. If it goes up over the months, the bank is ageing or a connection is getting loose.
- **[Black box](components/jk_rs485_bms/README.md#recorder-of-incidents)**: the last minute before an alarm or a cut-off, saved in the ESP32. It survives a restart.
- **[Countdown to the cut-off](components/jk_rs485_bms/README.md#countdown-to-the-overcurrent-cut-off)**: the seconds left before a BMS disconnects because of overcurrent.
- **[Watch of the settings](components/jk_rs485_bms/README.md#watch-of-the-settings)**: a warning when a setting is changed outside of the ESP, or is not the same in all the BMSs.

### See everything, fast

- **[Panel in the ESP32](components/jk_rs485_web/README.md)**: live values, cells, chart and incidents in the browser. No Home Assistant and no Internet needed.
- **[Short reads](components/jk_rs485_bms/README.md#short-reads-live_interval)**: current, voltage, SOC and alarms every 0.4 s, measured with two BMSs.
- **Home Assistant**: cells, temperatures, settings and every alarm by name, with [dashboards](#home-assistant-dashboards) ready to use.
- **Only the entities you want**: none of them is mandatory.
- **A BMS with a wrong address does not go unnoticed**: it appears in the list of BMSs found, even if it is not in the YAML.

### Change settings safely

- **Every change is verified**: it is read back from the BMS, and sent again if it was lost.
- **[Settings in a wrong order are refused](components/jk_rs485_bms/README.md#settings-that-are-refused)**: a BMS could cut off without a warning.
- **The battery capacity is read only** unless you allow it: on two JK-PB, changing it set the cycle counters to zero.
- **One change for all the BMSs**, if you want. The capacity and the charging and discharging switches are never copied.

### Tested

| | |
|---|---|
| Used every day | 2x JK-PB2A16S20P, hardware 14A, software 14.26, with an ESP32-S3 as master |
| Reported by users | JK-PB with hardware 15 and software 15.11 |
| Should work | Other JK-PB with software 14.0 or newer |
| Not tested here | JK-B with hardware V11A, through the RS485 adapter of JK. Other projects read them with the same protocol. If you try it, please [tell us](https://github.com/txubelaxu/esphome-jk-bms/issues) |
| Limit | 16 BMSs in a network, 15 when the ESP is the master |

Every change of the code is also checked automatically: tests on a simulated bus with up to 15 BMSs, and builds with ESPHome 2026.12 or newer.

### Good to know

- **Use it at your own risk.** The switches and numbers write to the BMS.
- **Better with all the BMSs as slaves** (addresses 1 to 15), so that the ESP is the master. When a BMS is the master (address 0), it sets the pace, there are no short reads, and its name, versions and RCV and RFV times cannot be read.
- **The password of the BMS can be read** (`info_device_password`, `info_device_setup_passcode`). Do not add those sensors unless you need them: whoever can see Home Assistant, its history or its backups would see the password.
- **An isolated RS-485 converter is recommended.** Without isolation, the ESP and whatever is connected to it share the ground of the battery.
- The black box and the panel need an ESP32. The rest is meant to work on an ESP8266 too, but it has not been tested there lately.

### Start

1. Connect the RS485-2 port of the BMSs to a TTL to RS-485 converter: [which port](components/jk_rs485_bms/README.md#which-port-and-which-address) and [wiring](components/jk_rs485_bms/README.md#schematics).
2. Choose an example: [2 BMSs](esp32-S3-example-jkpb-rs485_0master_2slaves.yaml) or [7 BMSs](esp32-S3-example-jkpb-rs485_0master_7slaves.yaml), for ESP32-S3.
3. Adjust the pins, and the addresses to the DIP switches of your BMSs.
4. For the inverter, use them with [YamBMS](https://github.com/txubelaxu/esphome-yambms): it joins the BMSs and tells the inverter how to charge, over CAN.

**[Full guide](components/jk_rs485_bms/README.md)** · **[What has changed](CHANGELOG.md)** · **[Versions](https://github.com/txubelaxu/esphome-jk-bms/releases)**

### Home Assistant dashboards

**[Cells, from the worst connection to the best](components/jk_rs485_bms/home_assistant_dashboards/cells_ranking.yaml)**: which nut or busbar to check first.

![Ranking of the cells by extra resistance, with sample data](components/jk_rs485_bms/home_assistant_dashboards/cells_ranking.png)

**[An oscilloscope, the internal resistance and how the banks share the current](https://github.com/txubelaxu/esphome-yambms/tree/main/HomeAssistant_Dashboards/Victron_ESS_2xJK_Energy#analytics)**: part of the energy dashboard of YamBMS. Made for one installation, so the names have to be adapted.

**[Your BMSs side by side](components/jk_rs485_bms/home_assistant_dashboards/bms_summary.yaml)**: every cell, with the highest and lowest voltage and resistance (Vmax, Vmin, Rmax, Rmin) marked.

![Summary of two BMSs, with sample data](components/jk_rs485_bms/home_assistant_dashboards/bms_summary.png)

Sample data in both pictures. For these two, paste the file in a "Manual" card and change the names of your BMSs. They need [button-card](https://github.com/custom-cards/button-card).

They show two different resistances. Rmax and Rmin come from the BMS and belong to the thin balance wires. The first dashboard uses the extra resistance that the ESP measures, which is the one of the busbars and their nuts.

More: [one with every setting and protection](components/jk_rs485_bms/home_assistant_dashboards/WHOLE_SYSTEM.yaml), and [the energy of a whole house](https://github.com/txubelaxu/esphome-yambms/tree/main/HomeAssistant_Dashboards/Victron_ESS_2xJK_Energy), with YamBMS and Victron.

## Bluetooth (BLE) or UART

+ New information about device: vendorid, hardware_version, software_version, device_name, device_password
  So, if you lose your password of your jk bms you can recover using this. Remove those sensors afterwards: whoever can see Home Assistant can see them.

ESPHome component to control and monitor a Jikong Battery Management System (JK-BMS) via UART-TTL or BLE [Click here](README_uart_ble.md) for more info.

## Support

Questions and problems: [open an issue](https://github.com/txubelaxu/esphome-jk-bms/issues). If you want to tip me for this work, you can buy me a coffee:

[!["Buy Me A Coffee"](https://img.shields.io/badge/buy%20me%20a%20coffee-donate-yellow.svg)](https://www.buymeacoffee.com/txubelaxu)

## License

[Apache 2.0](LICENSE)

## References
* https://www.youtube.com/@OffGridGarageAustralia
* https://github.com/syssi/esphome-jk-bms
* https://secondlifestorage.com/index.php?threads/jk-b1a24s-jk-b2a24s-active-balancer.9591/
* https://github.com/jblance/jkbms
* https://github.com/jblance/mpp-solar/issues/112
* https://github.com/jblance/mpp-solar/blob/master/mppsolar/protocols/jk232.py
* https://github.com/jblance/mpp-solar/blob/master/mppsolar/protocols/jk485.py
* https://github.com/sshoecraft/jktool
* https://github.com/Louisvdw/dbus-serialbattery/blob/master/etc/dbus-serialbattery/jkbms.py
* https://blog.ja-ke.tech/2020/02/07/ltt-power-bms-chinese-protocol.html
