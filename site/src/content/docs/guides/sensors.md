---
title: Sensor calibration
description: Accelerometer, gyro and compass calibration.
---

1. [Fetch parameters](../parameters/) first — the device lists are read from them
2. Navigate to the **SENSORS** tab. Each section lists what the vehicle actually
   has: chip name, bus and address, and whether a compass is external and in use
3. **Disarm before calibrating.** Every button here is disabled while armed
4. **Accelerometer** — press **CALIBRATE ACCELEROMETER**, then place the airframe
   as the vehicle asks (level, on each side, nose down, nose up, on its back) and press
   the button for each position. The vehicle drives the sequence; the panel
   reports when the airframe is in place. PX4 needs no button: hold each side
   still, in any order, and it takes it
5. **Gyroscope** — press **CALIBRATE GYROSCOPE** and leave the vehicle still.
   ArduPilot answers with a single ACK, which is the result. PX4 reports its
   progress, and starts over if the vehicle moves
6. **Magnetometer** — press **CALIBRATE MAGNETOMETER** and rotate the vehicle
   slowly through every orientation, keeping clear of metal, magnets and wiring.
   The sphere fills in as directions are covered: turn the airframe so the dim
   patches come round. Tick **Live attitude** to have the sphere, and the small
   aircraft inside it, follow the vehicle's roll and pitch. On ArduPilot the run ends with a per-compass verdict and
   a worst-fit figure in milligauss; press **ACCEPT CALIBRATION** if the vehicle
   is holding the offsets rather than storing them. PX4 runs side by side
   instead: put the airframe on each side it asks for and rotate it there. It
   draws no sphere, and saves the result itself
7. Reboot when it is done — new offsets take effect at boot, and there is a
   **REBOOT VEHICLE** button on the panel

Only one calibration runs at a time *per vehicle*: starting a second would
silently withdraw the first, so each section greys out the others while it is
busy. A run survives a tab switch and a vehicle switch — it belongs to the
aircraft it was started on and keeps advancing while you look elsewhere — and is
abandoned with a log line if the link drops.

  ![SENSORS tab](../../../../../screens/sensor_calibration.png)
