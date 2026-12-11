---
title: Radio calibration
description: RC calibration and channel mapping.
---

1. Fetch parameters first — **PARAMS → FETCH ALL**. Every WRITE on this tab is
   disabled until the vehicle's current values are known, and a red banner says so
2. Navigate to the **RADIO** tab and check the monitor: one row per channel the
   receiver is sending, so a radio that is off or unbound is obvious before you start
3. Click **START CALIBRATION**
4. **1 / 3 CENTRE** — centre the sticks, throttle fully down, then **CAPTURE**
5. **2 / 3 SWEEP** — move every stick and switch to both stops. The amber band on
   each bar is the travel recorded so far, and the progress reads against the
   channels actually carrying a signal, not the eighteen the protocol allows.
   **FINISH** when the count stops rising
6. **3 / 3 REVIEW** — check each channel's endpoints and trim, and tick **REV**
   where a stick runs the wrong way. A sweep cannot tell direction, so reversal
   is the one value you have to set; it is seeded from the vehicle so an
   already-correct radio is not un-reversed
7. **COMMIT** writes the lot after a confirmation naming the parameter count.
   **DISCARD** leaves the vehicle untouched

The calibration keeps recording while you look at another tab, or at another
aircraft — it is the vehicle and the radio doing the work, not the panel.

On PX4 the vehicle is put in RC calibration mode at **START CALIBRATION**, and
ignores the sticks until the run ends — by **COMMIT**, **DISCARD** or cancel. It
refuses this while armed. Reversal is written as `RCn_REV` there, `RCn_REVERSED`
on ArduPilot.

## Binding

Below the calibration: **BINDING** binds each axis to a channel (press
**DETECT**, move that stick), sets the six flight-mode slots, and, on ArduPilot,
binds an aux function to a channel. Each row writes on its own.

The flight-mode slots are ArduPilot's `FLTMODE1..6`, offered from the mode list
the vehicle published, or PX4's `COM_FLTMODE1..6`, offered from PX4's own mode
numbering. The slot the mode switch is in right now is marked. ArduPilot's bands
are fixed; PX4's follow the mode channel's calibration, and are worked out the
way PX4 does it. PX4 has no mode switch until `RC_MAP_FLTMODE` is set, which it
is not by default, so bind the MODE row first.

PX4 has no aux functions, so that section is hidden on PX4.

  ![RADIO tab](../../../../../screens/radio.png)

## Joystick

The **JOYSTICK** section above the radio's on this tab is separate from all of this: its
calibration stays on this computer and writes nothing to the vehicle. See
[Joystick](../joystick/) for how to set it up and fly with it.
