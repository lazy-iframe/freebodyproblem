---
title: Themes
description: Colour themes and how to make your own.
---

1. Navigate to **SETTINGS** tab
2. Select **Tactical** (default), **Retro Amber** or **Matrix**
3. Create custom themes by editing color values
4. Themes persist across sessions via `settings.json`

## Font

**SETTINGS → FONT** sets the UI in **JetBrains Mono** (default), **Geist Mono** or **Roboto**. The console is always JetBrains Mono.

- **SUBPIXEL**: sharper on most monitors
- **GREYSCALE**: for screens where letters have coloured edges, as on an OLED or a rotated monitor

## Shape and glass

Two switches under **SETTINGS → APPEARANCE** change the look without changing the colors. They are separate, and both work with any theme and with the CRT effects.

- **SIMPLE** or **ROUNDED** (default): square, solid panels, or rounded panels and controls with a small gap between them
- **SOLID** or **GLASS** (default): whether dialogs, menus and tooltips are filled, or frosted and see-through. Glass also frosts the instruments over the fullscreen map

Sliders beside them set the details. They apply as you drag, and **Ctrl**-click types a value:

- **CORNER RADIUS** (Rounded): 2 to 12 px for buttons, default 4. Larger boxes are rounder in proportion
- **BLUR STRENGTH** (Glass): 0 to 100%, default 5. At 0 the glass is clear, so what is behind a dialog can be read through it
- **TRANSPARENCY** (Glass): 0 to 90%, default 50
- **EDGE REFRACTION** (Glass): 0 to 100%, default 60. The rim of each pane bends what is behind it, like a bevel cut in the glass. At 0 the glass is flat

Glass needs OpenGL 3.3. On a driver without it, the switch is disabled and dialogs stay solid.
