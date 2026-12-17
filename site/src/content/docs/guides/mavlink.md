---
title: MAVLink inspector
description: Every message received and sent, decoded.
---

1. Navigate to **MAVLINK** tab
2. Choose **RECEIVED** for what the vehicle sends, or **SENT** for what the GCS sends it.
   The table lists each message's ID, name and rate
3. Click a message row to decode all fields in the detail panel below
4. Use the **REQUEST** panel to configure message intervals (MAVLink 2 only):
   - Enter message ID (e.g., `33` for GLOBAL_POSITION_INT)
   - Set rate in Hz (e.g., `10`)
   - Click **SEND** to apply

  ![MAVLINK tab](../../../../../screens/mavlink.png)
