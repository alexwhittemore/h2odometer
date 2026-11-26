# Water meter quickstart

**Prototype:** Results and battery life are not yet validated. Do not rely on the total for billing or leak protection; a power loss can lose several minutes of readings. The sensor sleeps for 10 seconds between roughly 15-second awake windows, so commands can take time to arrive.

1. **Prepare.** Connect the MMC5983MA to the sensor: SDA to GPIO 3, SCL to GPIO 2, plus 3.3 V and ground. Secure the magnetometer against the meter in its final position. Power the sensor and base.
2. **Connect.** With the firmware already installed and the base connected to Wi-Fi, open its IP address in a browser (currently [10.0.1.56](http://10.0.1.56/)). Check **Sensor Link Fresh** is ON, **Sensor Low Power Sampler Health** is 1, and **Sensor Low Power Read Errors** is 0. In Home Assistant, add the discovered **Water Meter Base** ESPHome device, or add it by IP.
3. **Calibrate the magnetic field.** This is automatic: a sensor with no calibration learns one from the first water that runs (**Magnetic Calibration Status** shows "Waiting for water to flow" until then), and a sensor that is moved, removed or bumped detects it and relearns (see [Removing and reinstalling](#removing-and-reinstalling-the-sensor)). To calibrate manually instead, turn **Magnetic Calibration Capture** on and wait for **Magnetic Calibration Status Code** 1. Run water to produce several magnetic cycles during the first 60 seconds, then turn capture off. Wait for status 2. If status is -1 or -2, retry; check the sensor position and flow.
4. **Enter a mechanical meter reading.** Ideally with no water running, read the mechanical meter in cubic feet and enter it, without commas and with up to three decimals (such as `319124.815`), in **Mechanical Meter Reading (ft³)**. Press **Apply Mechanical Meter Reading**. **Mechanical Meter Reading Status** shows "Waiting for the sensor" until the sensor applies it, normally within 10–20 seconds, then the result. The first reading sets **Water Meter Total** and starts the calibration baseline.
5. **Keep entering readings now and then.** Whenever you read the meter, apply the reading the same way. Each one corrects **Water Meter Total**. Once at least 1 ft³ has passed through the meter since the baseline, it also recalculates **Calibration Cubic Feet Per Cycle** from all the water since the baseline, so accuracy improves as more water is used.
   - A reading taken while water is flowing still corrects the total but does not change the calibration.
   - A reading below the baseline, or one that implies a calibration more than 10% different (a typo, or a moved sensor), still sets the total but restarts the calibration baseline from that reading; the volume per cycle is kept. If it was a typo, your next correct reading fixes the total.
   - A request the sensor doesn't confirm within 2 minutes is dropped, because the reading would be out of date by the time it arrived. Read the meter again and apply a fresh reading.
6. Compare **Water Meter Total** with the mechanical meter over time. Watch for increases in **Sensor Low Power Read Errors** or **Rejected Samples**. Home Assistant receives the total as a 32-bit float, so near 319,000 ft³ it moves in steps of about 0.03 ft³; the sensor itself keeps full precision.

## Removing and reinstalling the sensor

To charge the battery, take the sensor off the meter, charge it, and strap it back on. You don't need to touch the base page.

1. When the sensor is lifted off, it stops counting within a couple of seconds and undoes anything it counted while being handled. **Magnetic Calibration Status** shows "Sensor disturbed". Water used while it is off the meter is not counted.
2. Once it has been still for about a minute (on the bench or back on the meter), the status shows "Waiting for water to flow".
3. The next time water runs, the sensor relearns the field in its new position within a few disc cycles and carries on counting. The status shows "Relearned automatically", or "previous calibration still fits" if it went back exactly where it was. **Water Meter Total** continues from where it stopped, with the same **Calibration Cubic Feet Per Cycle**.
4. To account for the water used while it was off, enter a mechanical meter reading. After a move, that reading only corrects the total: it never changes the volume per cycle. Later readings keep refining the volume per cycle from all the water measured before and after the move.

If water is running while you reinstall the sensor, relearning can take up to about 30 seconds longer. If the new position makes every later reading disagree with the volume per cycle by more than 10% in the same way, the second such reading in a row replaces it (status code 6).

For first-time firmware installation, configure `wifi_ssid`, `wifi_password`, `lora_key`, and `sensor_ota_password` in `esphome/secrets.yaml`; use `esphome/build-base.sh BASE_PORT` and `esphome/build-sensor.sh SENSOR_PORT`. See [bring-up notes](esphome/BRINGUP.md) for limitations and wireless updates.
