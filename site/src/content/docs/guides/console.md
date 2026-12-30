---
title: Console
description: Commands to any vehicle with SWAin SHell, and PX4's own shell.
---

The console takes typed commands. It holds two shells:

- **SWAin SHell** (`swash`): commands to one vehicle or many, on ArduPilot and PX4 alike
- **PX4's system shell**: the selected vehicle's own shell, over the same link as the telemetry

![The console over the map: status reports from two vehicles, a comparison of their heights, an arm that was refused and a mode change that was accepted](../../../../../screens/console.png)

1. Press **/**, or click **>_** in the bottom right corner. The console slides up from the
   bottom of the screen
2. Type a command and press Enter. `help` lists them
3. Press **Esc** or click **×** to close the panel

- **/** also returns to the command line after clicking elsewhere
- **Up** and **Down** bring back earlier commands
- Drag the panel's top edge to change its height, which is remembered
- **COPY** puts everything in the console on the clipboard

## SWAin SHell

A line goes to the vehicle on screen, unless it starts with a prefix. The numbers are the ones
the app shows, `(2)`, not MAVLink system IDs.

| Prefix | Goes to |
|---|---|
| none | the vehicle on screen |
| `@2` | vehicle 2 |
| `@[1-4,6]` | vehicles 1 to 4, and 6 |
| `@all` | every connected vehicle |

### Commands

| Command | Does |
|---|---|
| `arm` `disarm` | asks first |
| `interlock high` `interlock low` | the motor interlock, ArduPilot only. Asks first |
| `takeoff 10m` | to a height above home |
| `land` `rtl` | |
| `mode guided` | changes flight mode |
| `goto north 20 east 10 alt 50` | moves by compass directions |
| `goto surge 10 sway 5` | moves forward and to the right, as the vehicle points |
| `goto lat 47.4 lon 8.5 alt 50` | goes to a position |
| `mission start` `mission pause` | |
| `param set NAME 5` | changes a parameter |
| `report status` | asks how the vehicle is. Also `report alt`, `report battery`, `report param NAME` and others |
| `report vehicles` | lists the connected vehicles |
| `script list` `script run NAME` | lists the [scripts](#scripts), or runs one |
| `script check NAME` `script show NAME` | looks for mistakes in one, or prints it |

`;` separates commands. Each waits for the vehicle to accept the one before. Braces send several
to the same vehicles:

```
@[1-4] { mode guided; arm; takeoff 10m; wait until alt > 9m; goto north 20 alt 10m }
```

The whole line is checked before anything is sent, so a mistake or a vehicle that is not
connected means none of it runs. If a vehicle refuses or does not answer, the rest of the line
is dropped.

### Replies

| Reply | Meaning |
|---|---|
| `[vehicle 2] WILCO: takeoff 10m` | the vehicle has accepted it |
| `[vehicle 2] UNABLE: arm: ...` | the vehicle has refused it, and why |
| `[vehicle 2] land: no answer...` | neither is known. It may still act |

`arm`, `disarm` and `interlock` name the vehicles they will reach and wait: press Enter to
confirm, or type `n`.

### Scripts

Lines to use again go in a file ending in `.swash`, in the `scripts` folder of the
[save folder](../../reference/configuration/). `script list` shows where that is, and makes it if it
is not there. `script run simple` then runs `simple.swash`:

```
# simple.swash
mode guided;
arm;
if (alt < 0.1m) {takeoff 10;
wait until alt == 10m;}
goto north 40m west 20m;
wait until arrived;
report status
```

It takes off only if the vehicle is on the ground, and reports once the `goto` is done.

Another, `survey.swash`, names its vehicle and takes its height from a variable:

```
# survey.swash
@2 {
    mode guided; arm; takeoff h; wait until alt > h - 1m
    repeat 4 { goto north 20; wait until arrived }
    rtl
}
```

- The whole script is checked before anything is sent, and mistakes are shown with their line. `arm`,
  `disarm` and `interlock` are confirmed once, at the start
- It uses the console's variables, so `h = 20m` before `script run survey` sets its height
- A refusal, no answer or a wait that runs out ends the script. So does CTRL-C
- `script check survey` only looks for mistakes, and says `script ok` if there are none. It goes by the
  variables and connected vehicles of that moment, so a script for `@2` needs vehicle 2 connected
- `script show survey` prints it with line numbers
- `script run`, `check` and `show` go on a line by themselves, and a script cannot run another

### Asking, waiting and deciding

`alt`, `speed`, `battery`, `heading`, `armed`, `arrived` and `mode NAME` stand for what the vehicle reports.
By themselves they show it, and they can be compared and combined with `and`, `or` and `not`:

```
@[1-3] alt > 5m and armed
@2 alt > @1 alt + 1m
wait until alt > 9m and speed < 1m/s for 30s
@[1-3] if battery < 30% { rtl } else { goto north 20 }
```

- `wait until` holds up the line until it is so for every vehicle, for 60 seconds at most unless
  `for` gives another limit. **CTRL-C** ends a wait
- `wait until arrived` waits for the end of the last `goto` on the line: within 2 m of the place, within 1 m
  of the height if one was given, and all but still. A long way needs a longer limit:
  `goto north 500; wait until arrived for 3min`. Not for planes, which circle and never stop
- `if` is decided for each vehicle by itself. If a vehicle has not reported what is asked, nothing
  in the `if` is sent
- `repeat 4 { goto north 20; wait until arrived }` does it four times. `repeat 10 while battery > 30% { ... }`
  looks before each pass and stops when it is false, for each vehicle by itself. 100 times is the most, and
  `arm`, `disarm` and `interlock` cannot be inside
- `h = 10m` sets a variable, used as `takeoff h` or `takeoff (h + 5m)`

The [Swash README](https://github.com/lazy-iframe/swash#readme) covers the whole language: units, frames,
groups with names, and which readings a prefix applies to.

:::caution
**CTRL-C** stops the line, not the vehicle. What was already sent is not undone.
:::

## PX4's shell

With a PX4 vehicle selected, **GCS** and **PX4** in the console's header switch between the two
shells. ArduPilot has no shell to connect to, so the switch is not shown.

**PX4** starts the vehicle's shell, with the prompt `nsh>` on a flight controller or `pxh>` in
SITL. `help` lists what the firmware has.

- **CTRL-C** stops a program that keeps running, such as `top`
- **END SHELL** frees the memory the shell uses on the vehicle. Closing the panel does not
  end the shell, so a command left running carries on

Each vehicle has a shell of its own, and output keeps arriving while the panel is closed or
another vehicle is on screen.

:::caution
Commands in PX4's shell run on the vehicle at once, with no confirmation, armed or not. The panel
shows a warning while the vehicle is armed.
:::
