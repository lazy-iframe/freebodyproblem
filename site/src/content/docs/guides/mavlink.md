---
title: MAVLink inspector
description: Every message received and sent, decoded.
---

1. Navigate to **MAVLINK** tab
2. Choose **RECEIVED** for what the vehicle sends, or **SENT** for what the GCS sends it.
   The table lists each message's ID, name and rate
3. Click a message row to decode all fields in the detail panel below
   - `NAMED_VALUE_FLOAT`, `NAMED_VALUE_INT` and `NAMED_VALUE_STRING` show every name received, each
     with its own value and rate
4. Use the **REQUEST** panel to configure message intervals (MAVLink 2 only):
   - Enter message ID (e.g., `33` for GLOBAL_POSITION_INT)
   - Set rate in Hz (e.g., `10`)
   - Click **SEND** to apply

  ![MAVLINK tab](../../../../../screens/mavlink.png)

## Values from Lua scripts

An ArduPilot Lua script can send its own values, with a name of up to 10 characters:

```lua
gcs:send_named_float("FUEL_FLOW", 3.2)
gcs:send_named_string("PUMP", "on")
```

Each name is kept separately. To see one on the telemetry grid, click a tile, choose
`NAMED_VALUE_FLOAT` or `NAMED_VALUE_STRING`, then the name. A name is listed once the vehicle has
sent it. The tile remembers it, and fills in again when the script next sends it.
