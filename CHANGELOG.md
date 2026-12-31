# What has changed

The RS-485 components, newest first. More about each version in the [releases](https://github.com/txubelaxu/esphome-jk-bms/releases).

## v2.7

Nothing breaks in an existing configuration. To have the resistance, add its sensor.

- New: the [resistance of each bank](components/jk_rs485_bms/README.md#is-a-bank-getting-worse), measured from the jumps of the current: `battery_resistance`. The [panel](components/jk_rs485_web/README.md) shows it, or how many jumps it has so far.
- A BMS that is not in the YAML is asked every 30 s, not all the time.
- 32 options that never got a value give a warning, and will be removed in a future version. They still work as before: nothing breaks.
- All the examples use the components of this repository. The ones for Bluetooth and UART downloaded the ones of [syssi](https://github.com/syssi/esphome-jk-bms), and most of them were no longer valid with them.
- `esp32-jk-pb-modbus-example.yaml` works again: it is the current one of [syssi](https://github.com/syssi/esphome-jk-bms), without the setup passcode.
- Two new Home Assistant dashboards: the cells from the worst connection to the best, and the BMSs side by side with Rmax and Rmin marked. The examples with two slaves have the sensors they need.
- The examples no longer show the password of the BMS in Home Assistant. If you copied an older one, remove `info_device_password` and `info_device_setup_passcode` from yours.

## v2.6

- A live [panel](components/jk_rs485_web/README.md) of all the BMSs served by the ESP32 itself, and a [recorder of incidents](components/jk_rs485_bms/README.md#recorder-of-incidents), like the black box of a plane

## v2.5

- Current, voltage, SOC and alarms every 0.4 s with short Modbus reads, countdown to the overcurrent cut-off, and a warning when a setting changes outside of the ESP. [Short reads](components/jk_rs485_bms/README.md#short-reads-live_interval), [countdown](components/jk_rs485_bms/README.md#countdown-to-the-overcurrent-cut-off), [settings](components/jk_rs485_bms/README.md#watch-of-the-settings)

## v2.4

- Settings in a wrong order are refused, and the battery capacity is read only unless you allow it. [Details](components/jk_rs485_bms/README.md#settings-that-are-refused)
- Faster readings (about once per second with a few BMSs), configurable polling times, every change of a setting is verified, and counters to check the bus. [See the options](components/jk_rs485_bms/README.md#options)

## Before v2.4

- Added RCV Time and RFV Time as Read & Write
- Control your BMSs settings (Numbers): cell_smart_sleep_voltage, cell_undervoltage_protection, cell_undervoltage_protection_recovery, cell_overvoltage_protection, cell_overvoltage_protection_recovery, cell_balancing_trigger_voltage, cell_soc100_voltage, cell_soc0_voltage, cell_request_charge_voltage, cell_request_float_voltage, cell_power_off_voltage, cell_balancing_starting_voltage, max_charging_current, charging_overcurrent_protection_delay, charging_overcurrent_protection_recovery_delay, max_discharging_current, discharging_overcurrent_protection_delay, discharging_overcurrent_protection_recovery_delay, short_circuit_protection_delay, short_circuit_protection_recovery_delay, max_balancing_current, charging_overtemperature_protection, charging_overtemperature_protection_recovery, discharging_overtemperature_protection, discharging_overtemperature_protection_recovery, charging_lowtemperature_protection, charging_lowtemperature_protection_recovery, 
  mos_overtemperature_protection, mos_overtemperature_protection_recovery, cell_count_settings, battery_capacity_total_settings, precharging_time_from_discharge

  Broadcast is possible with those settings too. The battery capacity and the charging and discharging switches are never copied to the other BMSs.
  Updated: 0master_2slave example & 0master_7slave example

- Control your BMSs settings (Switches) "balancing", "charging" and "discharging" switches. New "broadcast mode" to easy switch on/off every BMS in the network.

- New parameters added and new dashboards
  - New Dashboards (summary, cells, settings, protection) available [here](https://github.com/txubelaxu/esphome-jk-bms/tree/main/components/jk_rs485_bms/home_assistant_dashboards)
  - Multiple alarm signals: BATTempSensor1Absent, BATTempSensor2Absent, BATTempSensor3Absent, BATTempSensor4Absent, BATTempSensor5Absent, BatOVP, BatUVP, BatteryOverTemp, CPUAuxCommuErr, CellOVP, CellQuantity, CellUVP, ChOCP, ChOTP, ChSCP, ChUTP, ChargeMOS, CurSensorErr, DchOCP, DchOTP, DchSCP, DischargeMOS, DischargeOnFailed, GPSDisconneted, MOSTempSensorAbsent, ModifyPWDinTime, MosOTP, PLCModuleAnomaly, TemperatureSensorAnomaly, WireRes (thanks to [@jblance and @jrventer](https://github.com/jblance/mpp-solar/issues/460)
  - difference between: "switch status" and "real working status". Useful for balancing, for example: balancer could be ON, but balancing can be on or off, depending on conditions...
