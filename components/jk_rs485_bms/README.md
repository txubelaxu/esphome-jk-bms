# JK-PB over RS485

Reads and controls JK-PB BMSs (`JK-PBxAxxSxxP`) on their internal RS485 bus, the one that joins them, with one ESP for all of them. It uses the native frames of 308 bytes, so one answer brings all the cells, alarms and counters of a BMS.

* `jk_rs485_sniffer`: the bus. If one of the BMSs has the address 0, it is the master and the ESP listens. If none has it, the ESP asks.
* `jk_rs485_bms`: one per BMS, with its entities.

For a single BMS with standard entities, `jk_modbus` or the example `esp32-jk-pb-modbus-example.yaml` may be enough.

Tested on two JK-PB2A16S20P (hardware 14A, software 14.26) with an ESP32-S3 as master. Also reported to work on hardware 15.XA, software 15.11.

## Wiring

```
Usable any of the two connectors:
┌─────────────────────────┐           ┌─────────────────────────┐           ┌─────────────────────────┐           ┌─────────────────────────┐
│                         │           │                         │           │                         │           │                         │
│ O  O  O  O  O  O  O  O  │    OR     │ O  O  O  O  O  O  O  O  │    OR     │ O  O  O  O  O  O  O  O  │    OR     │ O  O  O  O  O  O  O  O  │
│ 1  2  3  4  5  6  7  8  │           │ 9  10 11 12 13 14 15 16 │           │ 1  2  3  4  5  6  7  8  │           │ 9  10 11 12 13 14 15 16 │
└─────────────────────────┘           └─────────────────────────┘           └─────────────────────────┘           └─────────────────────────┘
  │  │  │                               │  │  │                                              │  │  │                               │  │  │
  │  │  └──── GND                       │  │  └──── GND                               GND ───┘  │  │                          GND ─┘  │  │
  │  └─────── A                         │  └─────── A                                   A ──────┘  │                            A ────┘  │
  └────────── B                         └────────── B                                   B ─────────┘                            B ───────┘
```

Use an RS485 transceiver for 3.3 V. If it needs a direction pin, set `talk_pin`.

Give each BMS its own address with the DIP switches, and select the protocol `001 - JK BMS RS485 Modbus V1.0` in the JK app.

A complete configuration for two BMSs is in [esp32-s3-jk-pb-rs485-example.yaml](../../esp32-s3-jk-pb-rs485-example.yaml).

## Options

```yaml
uart:
  - id: uart_0
    baud_rate: 115200
    rx_buffer_size: 512   # a JK answer has 308 bytes, the 256 of ESPHome are not enough
    # ... pins

jk_rs485_sniffer:
  - id: sniffer0
    uart_id: uart_0
    talk_pin: GPIO4
    cell_info_interval: 5s
    settings_interval: 10s
    poll_interval: 750ms
    bms_poll_gap: 2500ms
    silence_after_answer: 100ms

jk_rs485_bms:
  - id: bms0
    jk_rs485_sniffer_id: sniffer0
    rs485_address: 0x01
    offline_timeout: 30s
```

`jk_rs485_sniffer`. These times are used when the ESP is the MASTER (mode 2). When a JK BMS is the master, it sets the pace:

| Option | Default | Range | Meaning |
|---|---|---|---|
| `cell_info_interval` | `5s` | 1 to 30 s | How often each BMS is asked for its cells, current, SOC and alarms |
| `settings_interval` | `10s` | 5 to 30 s | How often each BMS is asked for its settings |
| `poll_interval` | `750ms` | 100 ms to 5 s | Shortest time between two requests, to any BMS |
| `bms_poll_gap` | `2500ms` | 500 ms to 10 s | Shortest time between two requests to the same BMS |
| `silence_after_answer` | `100ms` | 50 to 400 ms | Silence left on the bus after a complete answer. Raise it if requests stay unanswered |
| `live_interval` | `0s` (disabled) | 200 ms to 10 s | Short reads between the complete answers, see below |
| `rx_timeout` | | | No longer used. Accepted so that old configurations stay valid |

#### Short reads (`live_interval`)

> Works on two JK-PB2A16S20P (hardware 14A, software 14.26) on RS485-2, with the ESP as MASTER: read every 0.4 s instead of 1.1 s, none unanswered in the first 5,000. Not tested yet with other models or with many BMSs.

A complete answer has 308 bytes and carries much that hardly changes. With `live_interval` the ESP also asks each BMS, between the complete answers, for 24 bytes with the voltage, current, SOC and alarms, using the standard Modbus read (function 03). Nothing is written to the BMS.

- It pays off with many BMSs: in the simulation, with 15 of them and the default times, a change of current is seen after 1.2 s on average instead of 17 s.
- Cells, temperatures and settings keep their own times, and a BMS still needs its complete answers to be online.
- A BMS that does not answer three short reads in a row, or refuses them, is left with the complete answers and asked again after 5 minutes. The log says so, and also the first time that it does answer.
- Only as MASTER (mode 2). `poll_interval` and `bms_poll_gap` do not limit these reads, `silence_after_answer` does.
- Home Assistant gets one update per read. Use a `throttle` filter in the sensors if they are too many for its database.

`jk_rs485_bms`:

| Option | Default | Range | Meaning |
|---|---|---|---|
| `offline_timeout` | from `update_interval`, 30 s or more | 10 to 120 s | Time without valid data until the BMS counts as offline and its values become unknown |
| `check_settings` | `true` | | Refuse the settings in a wrong order, see below |

### Countdown to the overcurrent cut-off

A JK cuts off when the current stays over its limit for its delay (90 A for 30 s, for example). Both are read from the BMS:

```yaml
sensor:
  - platform: jk_rs485_bms
    jk_rs485_bms_id: bms0
    overcurrent_time_left:     # seconds left, the whole delay while the current is right
      name: overcurrent time left

binary_sensor:
  - platform: jk_rs485_bms
    jk_rs485_bms_id: bms0
    overcurrent_warning:       # on once a third of the delay has passed
      name: overcurrent warning
```

It is an estimate, because JK does not document how it counts. It is on the safe side: a dip shorter than 2 s does not restart the count. The faster the current is read the better, see `live_interval`. To reduce the discharge in time, call `id(sniffer0).limit_discharge(total, normal)` every second, with the present and the usual maximum discharge current of the whole bank. It returns the usual maximum, or less after 5 s over the limit of any BMS: enough to bring it to 85 %. It is kept for a minute and then given back little by little. The inverter needs another source for the rest of the load.

### Watch of the settings

```yaml
text_sensor:
  - platform: jk_rs485_bms
    jk_rs485_bms_id: bms1
    settings_changed:          # against the copy saved in the ESP
      name: settings changed
    settings_different:        # against the first BMS configured, except the capacity
      name: settings different

button:
  - platform: template
    name: accept the settings
    on_press:
      - lambda: id(bms1).accept_settings();
```

They say `OK`, or for example `max discharging current 75 A (was 90 A)`. The copy is saved the first time that the settings are read. A change made from the ESP or Home Assistant updates it once verified, so only the ones made elsewhere (JK app, another master, an update of the BMS) are reported. A value has to be read twice in a row. `accept_settings()` saves the present ones as good. The charge and float times (RCV and RFV time) are read every 5 minutes only, so a change in them takes longer to appear.

### The measurement of the connections survives a restart

`cell_extra_resistance_*` needs hours of changing current. It is saved in the ESP every 6 hours and before an update or a restart asked for, and it goes on from there. After repairing a connection, start again with `id(bms0).reset_cell_extra_resistance();` in a button.

### Settings that are refused

Some settings only make sense in one order. In the wrong one the BMS can cut off without a warning. A change like that is not sent, the entity keeps its value, and the reason is in the log and in `get_last_failed_write()`:

- power off voltage ≤ undervoltage protection < its recovery
- undervoltage protection ≤ SOC 0% voltage < SOC 100% voltage < overvoltage protection
- request float voltage ≤ request charge voltage < overvoltage protection
- overvoltage protection recovery < overvoltage protection
- temperatures: each recovery on the safe side of its protection

To change several of them, start with the one that leaves room for the rest. If a BMS already has a wrong order, it can be corrected step by step. In a broadcast each BMS is checked with its own settings.

**The battery capacity is read only.** On two JK-PB (hw 14A, sw 14.26), a change set the cycle counters to zero and the SoC was wrong until the next full charge. To change it anyway:

```yaml
number:
  - platform: jk_rs485_bms
    battery_capacity_total_settings:
      name: "battery capacity"
      allow_write: true
```

### Faster readings

With the defaults, each BMS is read about every 5 seconds. To read a few BMSs about once per second:

```yaml
jk_rs485_sniffer:
  - id: sniffer0
    # ...
    cell_info_interval: 1s
    settings_interval: 30s
    poll_interval: 100ms
    bms_poll_gap: 500ms
```

This was measured with 2 BMSs (hw 14A, sw 14.26) and an ESP32-S3: a reading every 1.06 s, and 69,870 answers in 10 hours with none lost or damaged. All the BMSs share one bus, so with more of them each one is read less often. Other firmware versions have not been measured.

Reading faster also means more data for Home Assistant to store. A `throttle_average` filter on the sensors that change all the time helps. Keep it shorter than `offline_timeout`.

### Alarms

`errors` is a text with the names of the active alarms. `errors_bitmask` has the same as a number, but a number of ESPHome only holds 24 bits exactly and the BMS uses 29. `errors_bitmask_hex` has all of them, as `0x` and 8 digits, or `Offline`.

```yaml
text_sensor:
  - platform: jk_rs485_bms
    jk_rs485_bms_id: bms1
    errors:
      name: "errors"
    errors_bitmask_hex:
      name: "errors bitmask hex"
```

### When does the BMS set its SOC to 100%?

It depends on the `charging_float_mode` switch. Measured on two JK-PB (hw 14A, sw 14.26), other firmware may differ:

| `charging_float_mode` | The SOC goes to 100% when |
|---|---|
| off | the highest cell reaches `cell_soc100_voltage`, even with a high charge current. One bank jumped from 97% to 100% while it still took 54 A |
| on | the bank has stayed at `cell_request_charge_voltage` × number of cells for `cell_request_charge_voltage_time` |

It does not change the charge itself, unless the charger follows the voltages requested by the BMS.

### Is a cell badly connected?

`cell_resistance_XX` comes from the BMS and is the resistance of the thin balance wires. It says nothing about the busbars. `cell_extra_resistance_XX` does: it is how much more resistance each cell shows than the median cell of the bank, in mΩ, worked out from how the voltages move when the current changes.

```yaml
sensor:
  - platform: jk_rs485_bms
    jk_rs485_bms_id: bms1
    cell_extra_resistance_01:
      name: "Cell extra resistance 01"
    # ... up to 32
    cell_extra_resistance_max:
      name: "Cell extra resistance max"
    cell_extra_resistance_max_cell_number:
      name: "Cell extra resistance max cell number"
```

- The first value takes about an hour of normal use, with a current that changes. It is saved, see above.
- It is only measured with the median cell between 3.15 and 3.40 V and the balancer idle.
- Expect about ±0.05 mΩ. Negative values are normal: that cell is better than the median one.
- A cell clearly above the others has either a worse connection or more internal resistance. Check the nut, the busbar and the terminal, with the battery disconnected, and see whether the value goes down.

### Is the bus healthy?

These counters start at 0 when the ESP starts. Damaged answers or unanswered requests that keep growing point to the cable, the A/B polarity, the GND or times that are too short.

```yaml
sensor:
  - platform: template
    name: "RS485 answers received"
    accuracy_decimals: 0
    update_interval: 10s
    lambda: return id(sniffer0).get_frames_received();
  - platform: template
    name: "RS485 answers damaged"
    accuracy_decimals: 0
    update_interval: 10s
    lambda: return id(sniffer0).get_frames_damaged();
  - platform: template
    name: "RS485 requests unanswered"
    accuracy_decimals: 0
    update_interval: 10s
    lambda: return id(sniffer0).get_polls_unanswered();
```

For the changes you make to the settings there are also `get_writes_verified()`, `get_writes_retried()` and `get_writes_failed()`. Each change is read back from the BMS and sent again if it was lost.
