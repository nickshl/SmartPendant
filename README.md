# SmartPendant

A touchscreen pendant with a handwheel for **grblHAL** CNC machines. Jog, probe, run programs from an SD card and generate G-code from scripts with your own parameters, all at the machine and without a PC.

**[Buy assembled (US)](https://devtronic.square.site/)** · **[Build your own](https://github.com/Devtronic-US/SmartPendant)** · **[Firmware releases](https://github.com/nickshl/SmartPendant/releases/latest)** · **[Support the project](#support-the-project)**

![Image](https://github.com/Devtronic-US/SmartPendant/raw/main/Media/Devtronic_SmartPendant_1.png "Devtronic SmartPendant")

This repository holds the **firmware**. PCB files, BOM, schematic and the 3D printed case are in [Devtronic-US/SmartPendant](https://github.com/Devtronic-US/SmartPendant). The matching controller board is [Devtronic CNC Controller](https://github.com/Devtronic-US/CNC-Controller).

## What it does

* **Probing:** center finder, edge finder and tool length offset, with a precise mode that measures twice with the probe turned 180 degrees, so a bent or misaligned stylus doesn't matter.
* **Programs from the SD card:** a program that fits in memory is loaded, a bigger one is streamed line by line, and the screen follows the line being executed.
* **G-code from scripts:** facing, drilling, enlarging, thread milling, turning, grooving, threading and your own scripts. Pick a script, enter its parameters on the touchscreen and run the program it generates. See the [Scripts](Scripts) folder.
* **Jogging and overrides:** handwheel jog with selectable step, feed and spindle overrides, power feed and a virtual rotary table.
* **Tool table and tool change:** select tools, measure and enter offsets and diameters, and run programs with `M6`.
* **Mill and lathe:** the screens follow the controller's mode of operation.

## Compatibility

* Controller running latest GrblHAL

* Available UART port, or USB connection to a host program on a PC that speaks GrblHAL protocol(`Transport` setting: `USB`)

* Controller's UART port should be configured in "MPG & DRO mode"

Detailed instructions how to check compatibility are [available here.](https://www.youtube.com/watch?v=ToWwejkP6e4)

## Videos

* [SmartPendant - a way to control grblHAL based CNC machine without PC](https://youtu.be/z-IoQAUr2qA): what the pendant does
* [SmartPendant: new functions](https://youtu.be/iK3OrMbO5j4)
* [SmartPendant for grblHAL - now with scripts to generate gcode!](https://youtu.be/3LJ1njGXP9w)
* [How to measure precisely even if the probe isn't aligned](https://youtu.be/y3aCUWN57pM)
* [SmartPendant: is it compatible with my controller? How can I check?](https://youtu.be/ToWwejkP6e4)
* [SmartPendant kit: assembly instructions](https://youtu.be/WytGEaL6THc) ([in Russian](https://youtu.be/hrBeEUsN1O0))

## Hardware

### Purchase

Fully assembled pendant is available here (US only): https://devtronic.square.site/

### Using ordered PCB from PCB manufacturer

PCB files available there: [https://github.com/Devtronic-US/SmartPendant](https://github.com/Devtronic-US/SmartPendant/)

### DIY version from off the shelf components

To make this project yourself, you will need three essential parts:

* [WeAct BlackPill F411 25M HSE:](https://s.click.aliexpress.com/e/_DC6TlGd)

* [3.5" Display with touchscreen based on ILI9488 LCD controller and FT6236 touch controller](https://www.aliexpress.us/item/3256804935586911.html)

* [60 mm 6 pin 100 PPR handwheel](https://s.click.aliexpress.com/e/_DCFuJHr)

This handwheel also works with 3.3V, even though its listing specifies 5V only. The STM32F411 pins that the handwheel is connected to are 5V tolerant, so it can be powered from 5V too.
Note that the pendant itself needs a 5V power supply, it won't work from 3.3V.

### Case

![Image](https://github.com/Devtronic-US/SmartPendant/raw/main/Media/Devtronic_SmartPendant_Case.png "Devtronic SmartPendant Case")

* [3D printed Case](https://github.com/Devtronic-US/SmartPendant/)

## GRBLHAL Configuration recommendations

Consider turning on these options inside GRBLHAL General section:

* Work coordinate offset

* Overrides

* Enable when homing

## Tool change (M6)

A program with `M6` pauses at the tool change, the controller state is `Tool`. Change the tool and press `RUN` on the pendant(or cycle start on the machine) to continue. Jogging isn't possible while a program runs.

* `$341=0` - for tools with repeatable length(e.g. BT30). The controller doesn't move anything. Tool lengths come from the tool table(`G43 H`), the program has to raise Z before `M6` and move back after it, as CAM post-processors normally do.

* `$341=3` - for tools without repeatable length(e.g. R8). Z goes up on `M6`, after cycle start the controller measures the tool on the tool setter(G59.3 position) and returns. X, Y and Z have to be homed. **Homing clears the length reference: the first measurement after homing becomes the reference, not an offset. Measure the tool work Z was set with first**(e.g. an `M6` for it at the start of the program), otherwise Z is wrong for every following tool.

* `$341=1` and `$341=2` aren't recommended: cycle start is blocked until `$TPW` is executed, and the pendant can't send it during a program.

## Probing

### Center Finder

You can select which axes will be used for searching. Active axes are highlighted in red. For outside center finding 2 additional parameters are available: `DISTANCE` - how far to travel before lowering probe. `CLEARANCE` - lowering depth.

### Edge Finder

Active axes are highlighted in red. You can also select which direction to travel using `+` and `-` fields.
At the end of the process probe will be positioned at the very edge. `CLEARANCE` controls how far probe will be raised after the process.

`TIP DIAMETER` shows the probe ball diameter used to compensate the measured position. It is changed in Settings -> Probe -> Ball tip.

### Precise measurement

`PRECISE` button on Center Finder and Edge Finder performs 2 measurements with the probe turned 180 deg between them and uses the average, so a bent or misaligned stylus doesn't matter. Default state of the button is set in Settings -> Probe -> Precise by default.

The pendant asks to turn the probe by hand. If the spindle motor is a servo connected to a rotary axis of the controller(it holds the spindle, so the probe can't be turned by hand), set Settings -> Probe -> Spindle axis and Spindle speed: the pendant turns the probe itself and turns it back after the measurement, so the cable doesn't wrap around the spindle. Spindle speed is in degrees per second, -360 to 360: 360 turns the probe in 0.5 s, 180 in 1 s, 90 in 2 s. The sign sets the direction of the first turn.

**Important:** the spindle axis is a setting of the pendant, not of the controller. If the pendant is connected to another machine, or the controller is reconfigured, and that axis is a rotary axis there(a rotary table, for example), precise measurement will turn it. Check Settings -> Probe -> Spindle axis every time the pendant is used with a different machine.

### Tool Offset 

After using first tool, jog over probe and click `measure base` before changing. Change to the next tool and click `measure offset`. After process is completed, new tool offset will be set to match first tool length.

If the controller has a tool table, the tab works with it. The top window shows the selected tool and its offset from the table, the encoder selects the tool, a green border marks the current tool. Click the window to enter the offset by hand.
- `measure base` - with the probe or any tool which offset is already in the table.
- `measure offset` - measures the selected tool, writes its offset to the table and makes it current.
- `SELECT TOOL`(left button) - makes the selected tool current and applies its offset(`M61`), `DESELECT TOOL` - no tool, offset disabled.
- With ATC the buttons are `CHANGE TOOL` and `UNLOAD TOOL` and the tool is changed(`T M6`), `measure offset` loads the selected tool first.

- `DIAMETER` window(under the buttons) - diameter of the selected tool. Click it to enter the diameter, the pendant writes the radius to the table(`G10 L1 R`). Measuring or entering the offset doesn't change the radius.

A tool with zero offset is never applied. A tool with X or Y offset set in the table can't be selected from the pendant until its offset is measured or entered here, which clears them. The radius doesn't matter.

## Schematic

Schematic vesion 1.3(and later versions, only layout slightly changed):
![Image](https://github.com/Devtronic-US/SmartPendant/raw/main/Media/Schematic_Smart_Pendant_v1_3.png "Devtronic SmartPendant Schematic")

# Precompiled Firmware

Firmware HEX and BIN files of every version are attached to [Releases](https://github.com/nickshl/SmartPendant/releases). The latest one is always here: [latest release](https://github.com/nickshl/SmartPendant/releases/latest).

**Note:** version **0.042.1** changed the way settings are stored in EEPROM. The first start after updating from an older version resets all settings to defaults and shows "Some parameters set to default" - check the settings once after the update. Later updates keep the settings; a new setting starts with its default value and the same message is shown once.

To load new firmware [STM32CubeProgrammer](https://www.st.com/en/development-tools/stm32cubeprog.html) is used:
1) If your device programmed with version **0.027.0** or later, hold top edge (MPG) button. Otherwise (not programmed, update failure, older version) hold BOOT0 button on the back instead.
2) Connect SmartPendant to PC using USB-C cable (it should be powered only from the USB!) or hit reset button on the back if it already connected and powered.
3) Couple seconds later release MPG or BOOT0 button. Starting from version **0.046.1** the pendant with MPG button held starts normally, shows "UPDATE - Waiting for new firmware" on a black screen and restarts into bootloader - the button can be released as soon as the message appears. The message stays on the screen until new firmware is loaded.
4) Open STM32CubeProgrammer. In top right corner choose "USB" from drop down list.
5) If field "Port" in "USB Configuration" show "No DFU detected" click update button near it.
6) Click "Connect" button - STM32CubeProgrammer should establish connection and show current device memory content.
7) Click "Open File" in left to corner, select firmware HEX file, then click "Download" button in top left corner.
8) When flashing is done, close STM32CubeProgrammer and power cycle the device or short press NRST button on the device to restart it. 

**Note:** If during update you get an error, you may try to use a different cable, another PC, connect device to the PC via USB hub (that usually helps for some reason) or slightly heat up STM32F411 MCU with a hair dryer.
This error appears because STM32 bootloader uses internal RC oscillator to measure crystal oscillator frequency. According to Application Note AN2606, external crystal oscillator can be in range 4...26 MHz with 1 MHz step. However higher frequencies have lower error margin which in some cases can cause incorrect frequency detection and errors during bootload process.

**Scripts:** starting from version **0.047.0** the script interpreter is new, and `printfp()` is replaced by `fp1()`...`fp9()` - the number is how many decimals: `printfp(x, 1000)` is now `fp3(x)`, `printfp(x, 100)` is `fp2(x)`, and so on. A script on the SD card that still uses `printfp()` doesn't load("Function undefined") until it is changed; the scripts in the [Scripts](Scripts) folder are changed already. The language also follows C more closely: `&&` and `||` stop as soon as the result is known and `&&` binds tighter than `||`, `print()` evaluates all its arguments before it prints, string literals know `\t`, `\r`, `\\`, `\"` and `\'` besides `\n`, numbers can be hexadecimal(`0x1F`; a leading zero is still decimal, not octal), and `char` is signed. A script that uses recursion now has to say how deep it goes, with a line `#recursion_depth N` outside functions(otherwise deep recursion stops with "Script stack overflow"), and a line `#private` hides every parameter declared below it from the menu - handy for helper variables the operator shouldn't see; they start fresh every time the program is generated. Scripts also get new math functions: `muldiv(a, b, c)`(a * b / c without 32 bit overflow), `hypot(x, y)`, `sinr(r, angle)`/`cosr(r, angle)`(points on a circle, angles in 0.001 degree), `atan2(y, x)`, `min()`, `max()` and `clamp()`. A script that takes longer than a moment no longer freezes the pendant: it runs in the background with a "Generating" message, and its Abort button stops it - a script that never ends no longer stops by itself with "Script execution limit exceeded".

**Crash message:** starting from version **0.046.1** the firmware restarts the pendant if it crashes (a hardware watchdog) and shows the "CRASH" message after the restart. Please open an [Issue](https://github.com/nickshl/SmartPendant/issues) and describe what the pendant was doing, so it can be fixed.

**Not relevant anymore:** if flashing is successful, but firmware isn't work, check STM32CubeProgrammer log. If it says "sector 0000 does not exist" erasing operation wasn't successful and new firmware "merged"(write operation can only flip bits from 1 to 0) with old one. To fix this issue, press "eraser" button in bottom right corner and click "Ok" button in pop up window. After erasing is finished "Device memory" should show only FFFFFFFF. Flash new firmware after that. 

Starting from version **0.027.0** if firmware detects that top edge (MPG or KEY on BlackPill) button is pressed, it calibrates internal RC oscillator and makes jump to bootloader, which should mitigate problem described above.

# Building the firmware

To clone the project:

```
git clone --recurse-submodules https://github.com/nickshl/SmartPendant.git
```

`DevCore` is a git submodule. After pulling changes into an existing clone, update it as well:

```
git submodule update --init --recursive
```

## Building using the IDE

Import the project into [STM32CubeIDE](https://www.st.com/en/development-tools/stm32cubeide.html). Set Build configuration (Release/Debug) and build.

You can then download the firmware with [STM32CubeProg](https://www.st.com/en/development-tools/stm32cubeprog.html).

## Building from the command line

Prerequisites:

* gcc C/C++ compiler (arm-none-eabi-gcc)
* CMake (version 4.0.0 or newer)

Run CMake:

```
mkdir build
cd build
cmake -DCMAKE_TOOLCHAIN_FILE=./cmake/arm_none_eabi_gcc.cmake -DCMAKE_BUILD_TYPE=Debug ..
```
Now you can build the project using `make`.

## Host tests

Parts of the firmware(script interpreter, grblHAL communication, program sender, settings storage) can be built and tested on a PC with Python 3 and a C++17 compiler: `python3 Tests/host/run.py`. See [Tests/host/README.md](Tests/host/README.md) for what each test covers.

## Debugging

You can uncomment `#define SEND_DATA_TO_USB` line in `Application/GrblComm.h` file, recompile firmware. 
With that controller mirrors all GRBL communication protocol to USB-based com port.

# Support the project

SmartPendant is free and open source. If it saves you time at your machine, you can support its development:

* [GitHub Sponsors](https://github.com/sponsors/nickshl) (GitHub takes no fee)
* [Buy Me a Coffee](https://www.buymeacoffee.com/nickshl)
* [PayPal](https://paypal.me/nickshl)

Photos of your machine with the pendant are welcome too: open an [Issue](https://github.com/nickshl/SmartPendant/issues) or tag the project when you post them.

# License

SmartPendant firmware is free software under the **BSD-3-Clause license** - see [LICENSE](LICENSE). The same license covers the [DevCore](https://github.com/nickshl/DevCore) framework it is built on. Third-party components keep their own licenses, included in their folders:
- STM32 HAL drivers and CMSIS (STMicroelectronics) - BSD-3-Clause
- STM32 USB Device Library (STMicroelectronics) - ST SLA0044
- FreeRTOS - MIT
- FatFs (ChaN) - FatFs license (BSD-style)

The script interpreter (`Application/Little-C.cpp`, `Little-C.h`) is named in tribute to Herbert Schildt's Little C, whose book introduced the author to interpreters. It is a new implementation and is covered by the BSD-3-Clause license like the rest of the firmware.

# Thanks

Many thanks to Terje who made this project possible by adding another datastream to grblHAL.
