---
title: Console
description: PX4's system shell over MAVLink.
---

The console is PX4's own command shell, over the same link as the telemetry. It works with
PX4 only: ArduPilot has no shell to connect to.

1. Press **/**, or click **>_** in the bottom right corner. The console slides up from the
   bottom of the screen and starts the vehicle's shell, with the prompt `nsh>` on a flight
   controller or `pxh>` in SITL
2. Type a command and press Enter. `help` lists what the firmware has
3. Press **Esc** or click **×** to close the panel

- **/** also returns to the command line after clicking elsewhere
- **Up** and **Down** bring back earlier commands
- Drag the panel's top edge to change its height, which is remembered
- **CTRL-C** stops a program that keeps running, such as `top`
- **COPY** puts everything in the console on the clipboard
- **END SHELL** frees the memory the shell uses on the vehicle. Closing the panel does not
  end the shell, so a command left running carries on

Each vehicle has a console of its own, and output keeps arriving while the panel is closed or
another vehicle is on screen.

:::caution
Commands run on the vehicle at once, with no confirmation, armed or not. The panel shows a
warning while the vehicle is armed.
:::
