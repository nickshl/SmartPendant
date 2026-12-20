# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

Firmware for the **SmartPendant** — a touchscreen MPG/DRO pendant for **grblHAL** CNC controllers. Target MCU is an **STM32F411CEU** (WeAct BlackPill): 128 kB RAM, 512 kB flash, single-precision FPU only (`double` is soft-float and pulls in `__aeabi_d*`).

Hardware: an ILI9488 SPI display (480×320 panel driven **in portrait**, see below), an FT6236 capacitive touch controller, a 100 PPR quadrature handwheel, **seven buttons** (2 face, 4 side, 1 USR on the BlackPill — see `InputDrv::ButtonType`), a buzzer, a 24xx256 class I2C EEPROM (32 kB) for settings, and an SD card. It talks to the grblHAL controller over UART in **"MPG & DRO mode"**, either as a plain byte stream or through the framed transport (see `FramedUart` below), or - with the `Transport` setting on USB - over the USB CDC port to a host program on a PC that speaks the grblHAL protocol, always as a plain byte stream (see `UsbCdcUart` below).

### Screen geometry — derive from code, don't assume

The panel is 480×320 but `Application` sets `IDisplay::ROTATION_RIGHT`, so the framebuffer is **320 wide × 480 tall**. `GetScreenW()` returns 320.

| region | y |
|---|---|
| header | 0 – 40 |
| **area handed to a screen's `Setup(y, height)`** | **40 – 410 → 320 × 370 px** |
| status box | 410 – 442 |
| soft buttons | 444 – 480 |

Fonts available: `Font_4x6`, `Font_6x8`, `Font_8x8`, `Font_8x12`, `Font_10x18`, `Font_12x16` (names are width×height). A menu row fits 32 characters at `Font_10x18`.

## Repository setup (do this first)

`DevCore/` is a **git submodule** (https://github.com/nickshl/DevCore.git) and is **not vendored**. The base framework (`AppTask`, `DisplayDrv`, `SoundDrv`, UI widgets `UiButton`/`String`/`DataWindow`, `RtosTick`, HAL wrappers `StHal*`, display/touch/eeprom drivers, fonts) lives there.

```
git submodule update --init --recursive     # if cloned without --recurse-submodules
```

When a symbol isn't found in `Application/`, look in `DevCore/`.

DevCore from 07bb402 on requires `USE_UPDATE_TOP_BOTTOM` and/or `USE_UPDATE_LEFT_RIGHT` in `DevCfgUsr.h`; the draw function of a mode that isn't defined isn't compiled. SmartPendant uses top to bottom only, so a visual object in `Application/` defines `DrawInBufW()` under `#if defined(USE_UPDATE_TOP_BOTTOM)` and `DrawInBufH()` under `#if defined(USE_UPDATE_LEFT_RIGHT)`, as `DataWindow`, `Header`, `Tabs` and `Tetris` do. An object with only `DrawInBufW()` is invisible in left to right mode.

## Building

- **STM32CubeIDE** — import the project (`.cproject`/`.project`), build, flash with STM32CubeProgrammer.
- **CMake + arm-none-eabi** (CMake ≥ 4.0.0):
  ```
  mkdir build && cd build
  cmake -DCMAKE_TOOLCHAIN_FILE=./cmake/arm_none_eabi_gcc.cmake -DCMAKE_BUILD_TYPE=Debug ..
  make
  ```
  `CMakeLists.txt` globs sources from `DevCore/ Drivers/ Middlewares/ Src/ Startup/ Application/`. Key compile defs: `STM32F411xE`, `USE_HAL_DRIVER`, `SWAP_BUTTONS=1`. Post-build produces `.elf`, `.hex`, `.bin`, `.lst` and a size report.

### Host-testing self-contained components

The firmware as a whole only runs on hardware, but **several components build and run on a PC with small stubs**, and doing so has found real bugs that reading did not:

- `Little-C.cpp`/`Little-C.h` need nothing but standard headers. The pendant's position getters are host functions in `GCodeGeneratorScr.cpp`(`HOST_FUNCTIONS`); `run.py` and `script_checks.py` take them out of the file together with the menu parser and compile them against `Tests/host/menu.h` and the real `GrblComm`. Running all scripts in `Scripts/` through an old and a new build and diffing the emitted G-code is a strong regression test.
- `FramedUart.cpp` needs stub `DevCore.h`/`IUart.h`. A simulated controller implementing `PROTOCOL.md` plus fault injection (frame loss, bit corruption) verifies the protocol properly. Build the fuzzing suite with `-fsanitize=address,undefined` or it proves little, and change the fuzz seed before trusting a clean result — a fixed seed proves less than it looks like it does.
- `Decimal32.h` is header-only and fully host-testable.

`arm-none-eabi-gcc -Os -fstack-usage` and `arm-none-eabi-size` give real stack/flash numbers — prefer measuring to estimating. For a task's worst-case stack add `-fcallgraph-info=su`: the `.ci` files have every function's frame and its calls; virtual calls show only as `__indirect_call`, so a walk over the graph gives an upper bound, not the exact figure.

`Tests/host/run.py` builds the interpreter and communication layers with HAL/RTOS
stubs under AddressSanitizer and UndefinedBehaviorSanitizer, checks ProgramSender's
streaming timer, and compares all bundled scripts against a git baseline. See
`Tests/host/README.md`. The baseline interpreter must know every built-in the
scripts call: a `BASELINE_REF` older than the `GetMetricAxisPos…`/`GetImperialAxisPos…`
getters fails on any script that uses them.

`Tests/host/script_checks.py` checks what the bundled scripts cut: each script runs
through the real interpreter, `GrblComm` parser and menu comment parser over a sweep
of parameters, and the program is traced as a tool path(depth reached, no pass
deeper than the step, no rapid through material, modal state set and restored, menu
rows that fit). **Run it after any change to a script, the interpreter, the position
getters or the menu parser.** With `--grblhal-sim <grblHAL_sim>` every program is
also run through the real grblHAL parser. `Tests/host/script_mutations.py` puts
known bugs into the scripts and the firmware sources to prove the checks still
catch them - run it after changing a check. `Tests/host/README.md` describes each
check, the known issues the checks are told to excuse, how to run a single script
by hand and how to write a new check.

Which to run:
- `GrblComm`, `FramedUart`, `UsbCdcUart`, `ProgramSender`, `Decimal32`, `Little-C`, `NVM` - `run.py`(for `NVM` also with other seeds: `NVM_SEED`, `NVM_SEEDS`).
- A script, the interpreter, the position getters, the menu parser - `script_checks.py`(and `run.py` for the interpreter).
- A check in `script_checks.py` - `script_mutations.py`, it takes 5-10 minutes.
- `sender.h` and `stubs/` are doubles of the firmware: when a member is added to `ProgramSender` or a define to `DevCfgUsr.h` that the compiled code uses, add it there too, or `run.py` doesn't build.

**When verifying, delete the old binaries before rebuilding.** Stale executables printing "all tests passed" after a failed compile has caused false confidence more than once.

## Flashing / bootloader entry

From **v0.027.0** on, holding the **top-edge (MPG / USR) button** at power-on calibrates the internal RC oscillator and jumps to the STM32 system bootloader (DFU over USB-C) — see `Bootloader()` / `CalibrateHSI()` in `AppMain.cpp`. Since v0.046 the pendant first boots normally and shows the "UPDATE / Waiting for new firmware" message, then restarts to the bootloader the same way as the host command(`RebootToBootloader()`): the request is written to the backup register at start-up, so a crash before the message still lands in the bootloader through the watchdog reset. Older units use the BOOT0 button. Precompiled firmware lives in `Release/`.

## Architecture

### Startup (`Application/AppMain.cpp`)
`AppMain()` is the C entry point called from the CubeMX-generated `Src/` code. It auto-detects the crystal (8 vs 25 MHz) and configures the PLL; reads whether the last reset came from the watchdog(`wdt.IsResetCause()`) and clears the reset flags; jumps to `Bootloader()` if the backup register holds a request; otherwise, unless it was a watchdog reset(the button can be pressed while the pendant is in use), a held USR button writes the request and the pendant boots normally - `Application::Setup()` sends `TASK_UPDATE_MSG` to its own queue and `ProcessMessage()` calls `RebootToBootloader()` - the message needs the display task running, and no task runs its loop until all tasks finished `Setup()`, and the Tetris button is ignored; initializes the watchdog; instantiates HAL-wrapper objects for every peripheral (`StHalSpi/Iic/Uart/Gpio`, `ILI9488`, `FT6236`, `Eeprom24`); reads settings from EEPROM; then starts the FreeRTOS tasks: `DisplayDrv`, `SoundDrv`, `InputDrv`, and either **`Tetris`** (if the left-up button is held at boot — an easter egg) or the normal **`GrblComm` + `Application`** pair.

`NVM` is **not** a task — it's a plain class. `NVM::Init()`, called from `AppMain` before the scheduler starts, reads all settings through blocking `HAL_I2C_Mem_Read` with no RTOS primitives. That is what makes settings available in time to configure and choose the UART link layer. Reading at that point **only reads**: `Eeprom24::Write()` waits for the write cycle with `RtosTick::DelayMs()`, which does not wait before the scheduler starts, so a write there would fail after the first page. Defaults for missing settings are written by `NVM::GetReadResult()`, which `Application::Setup()` calls once, from the task.

### Task model
Everything of substance is a **singleton FreeRTOS task** subclassing `AppTask` (from DevCore), accessed via `X::GetInstance()`. Tasks override `Setup()`, `TimerExpired(interval)`, `ProcessMessage()` and `ProcessCallback(ptr)`, returning a `Result`. Cross-task calls are marshaled via `AppTask::Callback(...)`.

A message that can't be handled now is **re-queued to the front by `ProcessMessage()` itself** (see `GrblComm`: on `ERR_BUSY`/`ERR_UART_BUSY` it calls `SendTaskMessage(&rcv_msg, true)` and delays a tick). `AppTask` does not re-queue for you, but nothing is dropped either — this is the documented pattern.

### Screens (`IScreen`)
A stack of screens implementing `Application/IScreen.h` (`Setup/Show/Hide/TimerExpired/ProcessCallback`). `Application` owns `scr[]` and switches with `ChangeScreen()`, which calls the old screen's `Hide()` **before** the new screen's `Show()`. The screen set depends on the controller's mode of operation (MILL vs LATHE). Navigation is via `Header` page tabs (`Header::MAX_PAGES` = 8). Screens: DirectControl (MPG jog), OverrideCtrl, DelayControl (power feed), RotaryTable, ProgramSender, GCodeGenerator, Probe, Settings. `MsgBox` and `ChangeValueBox` are modal overlays. `MsgBox` has two soft buttons, "Continue" and "Cancel"; `SetLeftButton()`/`SetRightButton()` between `Setup()` and `Show()` rename one(not while it is shown), `""` doesn't show it, and its physical button then does nothing. `Setup()` brings both back.

`Tabs` (in `Application/`, not DevCore) has a `MAX_TABS` limit and `SetParams()` **silently clamps** to it — a tab beyond the limit just never appears.

Anything a screen leaves set in `Hide()` outlives it: screens are also torn down by the settings-changed re-init in `Application::TimerExpired()`, which bypasses `DisableScreenChange()`. Reset run/sequence state in `Hide()`.

### Input (`Application/InputDrv.*`)
Timer-driven task reading the quadrature encoder, buttons (debounced) and the FT6236. Screens **register** encoder/button callbacks in `Show()` and **remove** them in `Hide()`. Callbacks live in intrusive doubly-linked lists guarded by a mutex; new handlers are inserted at the **head**, and only the **first matching** handler is notified — so the most recently shown object wins, which is why a modal must be shown *after* the screen beneath it.

### grblHAL communication (`Application/GrblComm.*`) — the core, and the trickiest code
Singleton UART task, 1 ms tick. Parses real-time status reports (`<...>`), messages (`[...]`, e.g. `PRB:`/`TLO:`/`AXS:`), settings (`$...`), and `ok`/`error:` responses. Maintains a timing/handshake state machine for gaining and releasing MPG control. Axis data is stored in `[AXIS_CNT]` (=6, XYZABC) arrays; `GetLimitedNumberOfAxis(n)` is the safe accessor for iterating axes. Uncomment `#define SEND_DATA_TO_USB` in `GrblComm.h` to mirror traffic to USB CDC(inactive while the USB interface is in use).

`InitTask()` takes an **`IUart&`**, not a concrete UART, which is what lets `AppMain` hand it either the raw hardware UART or a `FramedUart`. `GrblComm` is unaware of which it got.

Numbers the controller reports(positions, offsets, probe result, feed, rpm, `$110`..`$115`) are stored as **`Decimal32`**, parsed from the text by `ParseDecimal()` with `Decimal32::FromString()` - never through `atof()`/`float`. A binary float can't hold most decimals: `4.035` read through one and scaled to um was 4034. `FromString()` returns how many characters the number took(0 - there is none), which is how `ParseProbeReport()` finds the separator after it. The getters turn a number into counts with `Decimal32::ToFixedPoint(scaler)`: exact for what the controller prints(3 decimals for mm and degrees, 4 for inches); extra decimals are cut, not rounded, like everywhere in `Decimal32`. There is no floating point left in `GrblComm`; keep it that way - dropping `atof()`/`strtof()` also made the image about 10 kB smaller.

Things that are easy to get wrong:
- **`[PRB:...]` is always in machine coordinates**, regardless of the `$10` WPos/MPos setting (grblHAL `report_probe_parameters()`). The axis-position getters convert by report frame; the probe getters must not.
- **Real-time commands are always a single-byte write** (`msg.id == 0`, `msg.cmd[1] = '\0'`), while g-code lines always carry a terminator and are ≥2 bytes. The framed transport relies on this to pick its channel — keep the invariant.
- **`PollSerial()` reassembles lines across read boundaries** and must keep doing so. Two control bytes are handled there, and **neither branch is dead code** even though nothing in `GrblComm` ever sends them — `FramedUart` injects both (see below). `ASCII_CAN` (0x18) clears the partial line and sets `skip_until_lf`, which discards everything up to the next terminator. `ASCII_NAK` (0x15) means the transport gave up on a command whose delivery is uncertain; it is handled like an `error:` response so a caller streaming a program stops rather than moving on.
- **Only the result of the last command sent is known.** `GetCmdResult()` answers for `send_id`; anything sent after a tracked command makes it read `Status_Next_Cmd_Executed`, which callers treat as a failure. Untracked commands(`SetAbsoluteMode()`, `RequestOffsets()`) go **before** the command a sequence waits for, never after it.
- **Every command builder sets the modes it depends on** in the same line: `G90`/`G91`, `G20`/`G21`, `G94` for feed moves and probing, `G17` for arcs. Screens and programs must not rely on a mode left by someone else, and nothing restores modes afterwards.
- **Tool table**(`[T:...]` lines of `$#`): the tool number is the index into `tool_table_z[32]` and `tool_table_r[32]`; Z and the radius are kept. A tool with an offset on any axis other than Z isn't usable(`IsToolUsable()`): `ChangeTool()` refuses it, so its offsets are never applied, and the Tool Offset tab shows it with a red border. `SetToolTableOffset()` zeroes those offsets. **The radius doesn't affect usability and is never sent with the offset** - G43 doesn't use it, cutter compensation(G41/G42) does, and G10 L1 changes only the words present. `GrblComm` knows only the radius: `GetToolRadius()` as reported, `SetToolTableRadius()` sends `G10 L1 P<n> R<r>` alone, with the decimals of the `Decimal32`. The Tool Offset tab shows and edits a **diameter** and converts: twice the radius rounded to report units, and d/2 with one more decimal when d is odd, so the controller keeps the exact radius(the reported one is rounded, so an odd last digit may come back one higher). On the Tool Offset tab the diameter window is under the offset buttons, only with a tool table; the base window and MEASURE BASE share the row below. The number of tools is published at `[TLO:]`, which follows the table in `$#`, so it doesn't change while the table is received. `ChangeTool()` puts the tool change(`T M6` with ATC from `$I` `NEWOPT`, otherwise `M61 Q`) and `G43 H`/`G49` in one block, so the current tool and the offset in effect never belong to different tools. `G43 H<n>` is sent for every tool, also with a zero offset: zero is a valid offset(the reference tool has it), the same as G49 in effect. `G49` is only for tool 0. MEASURE BASE sends nothing and changes no tool, also with ATC: base = probe position - active tool length offset(`[TLO:]`, re-read with `$#` first), so it doesn't depend on the selected tool and the work coordinates don't change. `[TLO:]` has all axes, or a single value for Z(grblHAL built with `TOOL_LENGTH_OFFSET_AXIS`, Grbl).

### UART link layer (`Application/FramedUart.*`)
`FramedUart` is an `IUart` that wraps another `IUart`, adding framing, CRC, sequencing, acknowledgement and retransmission for the grblHAL MPG link. The controller side is the **`Plugin_mpg_transport`** plugin; its `PROTOCOL.md` is normative, and when the document and `mpg_transport.c` disagree, **the code is correct**. `AppMain` decides which object to hand over, after reading settings and before creating the task. **Reboot only**; both ends must be configured to match, there is no negotiation and no fallback.

The block comment at the top of `FramedUart.h` is the design summary — read it first. Design points worth not re-deriving:

- Channel is chosen by write length (1 byte → real-time channel), never by inspecting content.
- Back pressure lives in `Write()` returning `ERR_UART_BUSY` per channel. `IsTxComplete()` means "can accept something" and is false only when *both* channels are waiting — gating it on acknowledgement alone delays a feed hold behind a retransmitting g-code frame (measured 2 ms → 302 ms).
- The acknowledge timeout is derived from the baud rate, so `SetBaudRate()` must be called **on the `FramedUart`**, not on the wrapped hardware UART. `NVM::ACK_MIN_MS` raises it and can never lower it — the timing rule is one-sided, and lowering it below the derived value makes every frame go out twice.
- `MAX_ATTEMPTS` counts **transmissions**, not retries. Timeouts and Naks share one budget, so a peer that keeps sending Nak can't hold a channel forever. Both paths go through `RetransmitOrDrop()`.
- Sequence 0 is reserved for the first frame after a reset; rotation is 1..255 wrapping to 1 (`NextSeq()`). Duplicate detection is the **sequence number alone** — adding the CRC would make suppression depend on the peer retransmitting byte-identically, and a peer that rebuilds a frame would get a move executed twice.
- **A command is always one frame and is never split.** The controller counts an inbound gap but deliberately does not act on it, so a split command lost mid-way would leave a fragment in grblHAL's line buffer that can still parse as valid g-code.
- When frames are lost, `FramedUart` writes `RESYNC_MARKER` (0x18) into the receive buffer ahead of the next payload, **atomically with it** — a payload must never reach the reader without it. This keeps the transport unaware of its reader; `GrblComm` already gave that byte the right meaning.
- When a **command** frame is given up on, `FramedUart` writes `CMD_LOST_MARKER` (0x15).
  This reports failure even while status reports keep arriving, when the status
  watchdog would not fire. Delivery is uncertain: the controller may have received
  the command and lost its acknowledgements. Only the command channel reports
  (`tx_channel_t::report_loss`); a real time frame has no response outstanding.
  The byte is **retried rather than dropped** if the receive buffer is full.

### USB link layer (`Application/UsbCdcUart.*`)
`UsbCdcUart` is an `IUart` over the CDC port, chosen by `NVM::TRANSPORT` = `TRANSPORT_USB`(reboot only). The block comment at the top of `UsbCdcUart.h` is the design summary. Points worth not re-deriving:

- Created on the heap(`Create()`) only when selected - static RAM is full, and a UART user shouldn't pay for it.
- The CDC class driver delivers received data and DTR only through the interface callbacks - there is no receive function to poll. `UsbCdcUart` has its own(`USBD_CDC_ItfTypeDef`, const, in flash) and installs them with `USBD_CDC_RegisterInterface()` in place of the generated ones in `Src/usbd_cdc_if.c`(unchanged). That is done once by `UsbCdcUart_RegisterInterface()`, called from the `USB_DEVICE_Init_PostTreatment` USER CODE section of `Src/usb_device.c` - after `MX_USB_DEVICE_Init()` has registered the generated ones, which `USBD_Init()` would clear otherwise. Without the object(UART interface) it does nothing.
- `Write()` is zero-copy like the UART DMA: the caller's buffer must stay valid until `IsTxComplete()`. It returns `ERR_UART_BUSY` while a transfer is pending and never waits.
- Receive has flow control, not loss: the OUT endpoint is armed again only with room for a packet in the ring, otherwise `Read()` arms it after making room.
- The link is open while the device is configured and the host holds **DTR** - Linux `cdc-acm` sets it on `open()` and drops it on `close()`, no code on the PC side. A closed link discards writes like an unplugged UART and aborts a pending transfer at once - otherwise the next session to open the port would receive, and execute, a command the previous one never got. A transfer not taken within `TX_TIMEOUT_MS`(250 ms) is aborted too: a host that keeps DTR after closing(`stty -hupcl`) or stopped reading. DTR comes through `CdcControl()`(`SET_CONTROL_LINE_STATE`); `CdcInit()`/`CdcDeInit()` clear it.
- `SEND_DATA_TO_USB` mirrors into the same endpoint; `GrblComm::SendToUsb()` keeps it quiet while the USB interface is in use.
- `Tests/host/usb_cdc_uart.cpp`(part of `run.py`) runs the real class over a simulated CDC class driver and host.
- USB identity: VID/PID stay ST's 0x0483/0x5740; manufacturer "Devtronic" and product "SmartPendant" are set in CubeMX(`.ioc`, `usbd_desc.c`), so host software can match the pendant(e.g. a udev rule on `ATTRS{manufacturer}`/`ATTRS{product}`). In USB mode `UsbCdcUart::Create()` replaces `FS_Desc.GetSerialStrDescriptor`: the serial is all 96 bits of the unique ID, 24 hex digits(`BuildSerialDescriptor()`), built in the shared `USBD_StrDesc`. Only all 96 bits are guaranteed unique; the generated 12-digit serial drops the wafer number. In UART mode the generated serial stays.
- **Watchdog**: IWDG in CubeMX(prescaler 32, reload 500 - about 500 ms, the internal oscillator makes it 0.35-0.95 s), with "Do Not Generate Function Call" for `MX_IWDG_Init` - `StHalIwdg` calls it. Release builds only(`WATCHDOG_RELAXED` under `!defined(DEBUG)` in `DevCfgUsr.h`): the DevCore `WatchdogTask` is a timer that starts the IWDG at its first tick and refreshes it every 100 ms, so only a crash(fault, scheduler or timer task stop) resets the pendant - tasks may block for a long time(scripts, SD card). After a watchdog reset Application shows a "CRASH" message asking to open an Issue on GitHub(after the NVM error message, if any). Strict mode isn't usable: SD card writes block the Application task, and InputDrv/DisplayDrv get no CPU meanwhile(a script runs in 16 ms slices, see below).
- **Host commands**: a line `[SMARTPENDANT:<cmd>]` from a host program on a PC, over any transport - over UART through a USB-UART adapter, with no controller connected. grblHAL can't send such a line(its messages are `[MSG:...]`, `[PRB:...` and so on, program comments come as `[MSG:...]`), and the reboot is refused unless the state is Idle or Unknown, so no guard is needed. The pendant answers with `;$SMARTPENDANT:<answer>` as an ID 0 message(in queue order, nothing waits for `ok`) - **the host must not answer it with `ok`**, an unexpected `ok` would be taken as the response to the command in flight. Unknown commands are ignored.
  - `VERSION` -> `VERSION=0.044.1`(the Info tab format).
  - `BOOTLOADER` -> `BOOTLOADER=OK` while the state is Idle or Unknown(no controller), else `BOOTLOADER=BUSY`. The OK answer is written directly by the GrblComm task(it blocks with `RtosTick::DelayMs()` until the transmitter is free and the answer is sent - it reboots anyway), then it calls `RebootToBootloader()`(AppMain.cpp): it shows a message box(`Application::GetMsgBox()`) and waits until the display has drawn it(three gives of the binary update semaphore), writes a magic value to `RTC->BKP0R` and calls `NVIC_SystemReset()`. The box stays on the screen through the update: `LCD_RST` and `LCD_CS` start high(`.ioc` PinState, `gpio.c`), so a reset doesn't reset the display, and `AppMain()` pulls `LCD_RST` low itself only when no bootloader was requested - on power up that keeps garbage off the screen until the driver initializes it. `HAL_DeInit()` in `Bootloader()` resets the GPIO ports, so it then sets the internal pull-up on `LCD_RST`(PA3) to keep it high during DFU - the ROM bootloader doesn't use PA3 on the F411. `LCD_CS`(PA4) is SPI1_NSS of the ROM bootloader, pulled down with SCK/MOSI, so no clock reaches the display. Host tests replace it with a counter(`stubs/DevCore.h`). `AppMain()` checks and clears it(`CheckBootloaderRequest()`) and takes the same `Bootloader()` path as the USR button - it calibrates HSI against the crystal, which the ROM bootloader needs for USB DFU to work on every board. The backup register survives the reset: `HAL_RCCEx_PeriphCLKConfig()` resets the backup domain only when the RTC clock source changes, and both RTC setups(`tim.c`, `DetectCrystalValue()`) select HSE. The pendant then is the ST DFU device on USB(`dfu-util ... :leave` starts the new firmware), and the ROM bootloader also listens on USART1 - the pendant's UART pins(`stm32flash` through a USB-UART adapter; the pull-down on RX keeps noise from selecting it).

### Settings / NVM (`Application/NVM.*`)
Settings live in a **24xx256 class I2C EEPROM** (`Eeprom24`): 32 kB, 512 pages of 64 bytes, ~1,000,000 write cycles **per page**, 5 ms self-timed write. Early boards had MB85RC256V FRAM and some comments still said so — it was replaced with EEPROM to cut cost, and the two behave nothing alike.

**Two banks, one page per setting, alternating writes.** The chip is split into two banks of 256 pages(bank 0 - pages 0-255, bank 1 - pages 256-511). Each setting owns one page number, the same in both banks, and that page holds one 12 byte record, little endian:

| field | size | |
|---|---|---|
| `id` | 2 | the `NVM::Parameters` value: tells which setting the record belongs to |
| `seq` | 2 | incremented on every write of this setting, wraps around |
| `value` | 4 | `int32_t` |
| `crc` | 4 | `Crc32()` of the 8 bytes above |

The page number is **not** the enum value: a setting gets its page when it first appears, the lowest page no known setting uses(`GetFreePage()`), and keeps it. Settings are found by scanning, so the enum values only have to be unique and stable.

- **Writing**(`SetValue()`) writes **at once**: one page, into the bank that doesn't hold the newest record, with `seq + 1`. So the other bank always keeps the previous value, and a power loss during the write destroys only the page being written: after a restart the setting has the old or the new value, never the default. The RAM value, `bank` and `seq` change only if the write succeeded; on error the old value stays and the error is returned(callers ignore it, nothing retries). Each call blocks ~5 ms on the I2C bus shared with the touch controller, and **every call is a write** - don't call it at machine rate or on every encoder click. That is why the tip diameter on the Probe screen is shown only; it is edited in Settings -> Probe -> Ball tip.
- **Reading**(`Init()` -> `ReadData()`): each bank page by page. A record counts if its CRC is right and its ID is a known setting; of two, the greater `seq` wins(`(int16_t)` difference, so the wrap works). The scan of a bank stops when it has found as many known records as there are settings - about 50 reads when every setting is in both banks; a missing setting makes it read all 512 pages. A read error stops the scan and is reported.
- **Missing settings**(`GetReadResult()`): only if reading succeeded, each setting without a record gets a free page and its default **written twice**, into both banks, so the next boot stops early. The result is then `ERR_INVALID_DATA` and `Application` shows "Some parameters set to default" - that is every first boot and every firmware with a new setting. After a read error nothing is written and the message asks to restart. `GetReadResult()` writes, so it is called once.
- Wear: one page write per change, alternating between the two pages of the setting.
- Reads above address 255 need DevCore 07bb402 or newer: before it `StHalIicThreadSafe::Transfer()` passed only the low byte of the address to `HAL_I2C_Mem_Read()`.

Rules:
- **The enum value is the permanent ID stored in the record.** Never change one and never give the value of a deleted setting to a new one: the old records would be read as the new setting. A setting whose units or meaning change needs a new ID. Nothing checks for two settings with one ID.
- A new setting needs an enum value, a line with its default in `NVM::data[]`(`PARAMS_CNT` counts them), a name in `SettingsScr::GetMenuString()` and its row. The enum ranges(General 1-31, MPG 32-63, Probe 64-95) exist for `SettingsScr`, see the invariants.
- There is no format version: `EEP_VERSION` in `Version.h` is not used by `NVM`. Old firmware data(one struct at address 0) has no valid records, so the first boot of this format loads defaults.
- Downgrade: older firmware doesn't know the newer settings, treats their pages as free and may give them to its own settings; going forward again those settings load defaults.
- A full bank isn't handled: `GetFreePage()` returns 256 when all pages are taken, which is outside the bank. It needs 256 settings.

`Tests/host/nvm.cpp`(part of `run.py`) runs the real `NVM.cpp` over a simulated chip: power loss during changes and during the first-boot writes, with every kind of page damage, read and write errors, the sequence wrap, page reuse and random use against a model. **Run it after any change in `NVM.*`, with other seeds too.** Two earlier versions of the bank selection(rollover to a third bank; every write into the same bank) passed reading and broke on a power loss; the test catches both.

Link parameters are `BAUD_RATE`, `TRANSPORT`, `FRAME_ATTEMPTS` and `ACK_MIN_MS`. The last two mirror controller settings and should be set to the same values; they are applied immediately, while baud and transport need a reboot. `TRANSPORT`(`NVM::Transport`) is plain UART(0, default), framed UART(1) or USB(2); an unknown value is plain. There is no framed transport over USB: USB has its own error checking and retransmission. With USB the UART settings don't apply. The Settings row shows `(reboot)` while the value differs from the transport in use.

### Script-driven G-code generation
`GCodeGeneratorScr` runs user **scripts** through an embedded C interpreter (`Application/Little-C.*`) to emit G-code, handed to `ProgramSender`. Scripts live in the `Scripts` folder on the SD card: **`.ms` = mill**, **`.ls` = lathe**; the list shows the ones for the controller's mode of operation(all of them when it isn't connected). The bundled ones are in `Scripts/` of this repository and are the best examples: read one of the same kind before writing a new one.

How a script is used: the operator picks it, the generator loads it(`CalculateRequiredSize()`, a buffer of that size, `Compile()`) and shows **every global variable as a menu row** - those are the parameters. The operator edits them(a number in a value box limited to min..max, an enum from its list) and presses Generate(only in Idle or Unknown state): `Execute()` runs `main()`, whatever it prints is the program. It runs in slices of 16 ms(`SCRIPT_SLICE_MS`): the first one right away, the rest from `TimerExpired()`, every 20 ms, so display and input get the remaining 4 ms. A script that doesn't end in its first slice shows a "Generating" message box with one button, Abort; leaving the screen(or a change of controller settings that sets the screens up again) aborts too. The box has a callback of its own(`ProcessAbortCallback()`, given back to Application when generation ends) that acts only while the script runs: an Abort queued while the script ends must not release the buffer behind the error box that follows, or reach another screen. When the script ends the box goes away and the program goes on, or an error box comes instead. It goes to `ProgramSender` as a loaded program and, if `NVM::SAVE_SCRIPT_RESULT` is on, to `Result.nc`. The output buffer is the largest free block of the heap, tens of kB.

#### Parameters
Every global is a parameter, so **working variables must be locals**. Parameters are `int`, their order is the menu order, and the trailing comment is the menu row:

```c
int rough_step = 3000;  // Rough step; 1000; mm; 0; 1000000
                        //   label   ; scaler; units; min; max
int coolant = 0;        // Coolant; 0; Flood; Mist; None
                        //   label; 0 marks an enum; values shown for 0, 1, 2, ...
```

- The value is an integer in scaler units: with scaler 1000 and `mm`, 3000 is 3.000 mm. The scaler is a power of 10 and sets the decimals shown and entered. Use `mm` with 1000(um), `mm/min`, `rpm` and `cnt` with 1. min and max are in the same units as the value.
- An enum parameter holds the index of the chosen value: 0 for the first.
- The label is at most 23 characters, the units at most 7, and label plus value must fit the 32 character menu row, for the minimum, default and maximum and for every enum value. The label contains every word of the variable name, in any case, and may add some(`rough_step` - "Rough step", `clearance` - "Dive clearance"; "position" may be left out: `start_x_position` - "Face Start X").
- The menu has room for 31 parameters(the last row is Generate).
- A parameter's initializer runs when the script is loaded(`Compile()`) and when the operator resets the parameter, so it can be a getter: `int start_x_position = GetMetricAxisPosX();` offers the current position as the default(`Facing.ms`).
- A direction can be a signed value(a negative length cuts toward -X) or an enum(`Facing.ms` has one); say which in the comment at the top.
- Use the names the bundled scripts use for the same thing: `feed`, `..._feed`, `speed`/`..._speed`(0 - the script doesn't start the spindle; minimum 0, default 0), `coolant`(Flood, Mist, None), `clearance`.
- Pick realistic limits for a machine this pendant drives - they are what keeps a typo from making a program that can't be run or doesn't fit the buffer.

#### The language
Little-C is a small subset of C, compiled to bytecode when the script is loaded and run by a virtual machine. What a script can use:

- types `int`(32 bit, overflow wraps) and `char`(8 bit, **signed** on every platform); no arrays, pointers, structs, floating point, preprocessor;
- `if`/`else`, `while`, `do`/`while`, `for`(any part may be empty, the comma operator in its parts), `switch`/`case`(constant expressions, no duplicates)/`default` with fall-through, `break`, `continue`(in a `switch` it belongs to the loop around it), `return`;
- functions with `int`/`char` parameters returning `int`, `char` or `void`(no type is `void`: `main()` is written without one); called before their definition, recursion possible with `#recursion_depth`(see below). The argument count must match; falling off the end of an `int` function returns 0; no prototypes;
- operators with C precedence and associativity: `+ - * / %`(integer: division cuts toward zero, `INT_MIN / -1` is `INT_MIN`), `= += -= *= /= %=`, `++ --`, `== != < <= > >=`(`a < b < c` is `(a < b) < c`), `&& || !`(they stop as soon as the result is known, `&&` binds tighter than `||`), `?:`, the comma operator, unary `-` and `+`; **no** bit operators(`& | ^ ~ << >>`) - a clear error;
- the type of an expression follows C: any operator gives `int`; an expression is `char`(printed as a character) only if it is a `char` variable, a character constant, a call of a `char` function or an assignment to a `char` variable;
- locals declared anywhere in a block or in `for(int i = 0; ...)`, several in one line and with an initializer(`int a = 1, b;`), zeroed by a declaration without one; a local may hide a global;
- globals are declared before they are used; their initializers can call functions defined anywhere;
- `return 0;`(or `return;`) from `main()` ends the script early - with nothing printed it is an empty program, the way to say there is nothing to cut. `main()` is the only `void` function that may return a value; it is ignored;
- numbers decimal or hexadecimal(`0x1F`; a leading zero is still decimal, not octal), a number that doesn't fit `int` is an error;
- two directives, each alone on its line outside functions: `#recursion_depth N`(0...1000; the largest counts if repeated) reserves stack for N levels of recursion(see the stack below), and `#private`(the first counts) hides every global declared below it from the menu - the operator doesn't see or change them(`GetGlobalVariablesCnt()` counts only those above it). They are the script's own variables, not parameters: `Execute()` runs their initializers again before `main()`, so they start fresh on every Generate and see the parameters as they are now(what those initializers print goes into the program). Public globals keep their values. Any other `#` is an error;
- `//` and `/* */` comments, character constants `'x'`, escapes `\n \r \t \\ \" \'`(any other is an error), string literals of any length, only as arguments of `print()`/`println()`/`puts()`(also as both branches of a `?:` there: `direction ? "G3" : "G2"`).

Everything that can be found before the script runs is an error when it is loaded: undefined names, argument counts, a `void` value used, `break` outside a loop and so on.

Built-ins:

| function | does |
|---|---|
| `print(a, b, ...)` | evaluates all its arguments first(like `printf()`: `print("A", f())` with `f()` printing `B` gives `BA`), then prints them: a string literal as it is, an `int` as a number, a `char` as a character, `fpN()` with N decimals |
| `println(a, b, ...)` | the same and a new line; `println()` - only the new line |
| `fp1(x)` ... `fp9(x)` | only as an argument of `print`/`println`(or both branches of a `?:` there, with the same N): prints `x / 10^N` with exactly N decimals(`fp3(-1500)` - `-1.500`, `fp2(-5)` - `-0.05`). It prints nothing by itself, so `fp3(x);` or `a = fp3(x)` is an error. Replaces `printfp(x, 1000)` of older firmware |
| `puts("text")`, `putch(c)` | a string literal and a new line, one character(`putch` returns its argument) |
| `abs(x)`, `sqrt(x)` | integer; `abs(INT_MIN)` is `INT_MIN`, `sqrt` cuts, 0 for 0 and negative |
| `muldiv(a, b, c)` | `a * b / c` with a 64 bit product, rounded to nearest(halves away from zero): use it instead of splitting multiplications to dodge 32 bit overflow. "Division by zero", "Result out of range" past `int` |
| `hypot(x, y)` | square root of `x*x + y*y` in 64 bits, rounded - `sqrt(x*x + y*y)` overflows past 46 mm in um |
| `sinr(r, a)`, `cosr(r, a)` | `r * sin(a)`, `r * cos(a)`, `a` in millidegrees(any value), rounded: points on a circle, chamfers, tapers. CORDIC, 64 bit, exact to rounding |
| `atan2(y, x)` | angle of `(x, y)` in millidegrees, -179999...180000; 0 for `(0, 0)` |
| `min(a, b)`, `max(a, b)`, `clamp(x, lo, hi)` | `clamp` with `lo > hi` stops the script with "Clamp limits reversed": a miscalculated limit must not move the machine |
| `GetMetricAxisPosX/Y/Z()` | position in um whatever the controller reports |
| `GetImperialAxisPosX/Y/Z()` | position in 0.0001 inch whatever the controller reports |
| `GetAxisPosX/Y/Z()` | position in the units the controller reports(`$13`) - avoid, the script then depends on the setting |
| `IsLatheDiameterMode()` | 1 if the lathe X is in diameter(G7) |

Limits that scripts run into(defines in `Little-C.h`, each can be defined before the header is included):

- a **program line** must stay within 80 characters(`TextBox::MAX_LINE_LEN`), with the longest numbers the parameters allow, or the program is refused;
- a script without recursion always has the stack it needs(every function's frame once). Recursion needs `#recursion_depth N`: it adds N frames of the largest function, so at least N levels fit; without it a recursive call gets only what happens to be left. A call whose frame doesn't fit stops the script with "Script stack overflow": prefer a loop to recursion;
- statements, parentheses, calls and `?:` nest at most 20 deep in the text(`LITTLEC_NEST_DEPTH_MAX`): the compiler recurses over them and the Application task's stack is 6 KB. The bundled scripts need 16; deeper is "Nesting is too deep" when the script is loaded;
- 8 bit operands: 256 globals("Too many globals"), 256 functions("Too many functions", `main()` included), 254 parameters and locals alive at once in a function("Too many locals"), 255 arguments of `print()`("Too many arguments"); 32 parameters("Parameter error"). Program text and bytecode up to 64 KB each(`LITTLEC_ADDR_TYPE`; "Program listing too big", "Compiled program too big");
- `main()` has no time or work limit: it runs in slices until it ends, a job too big for the output buffer stops with "Output aborted" and a loop that never ends and prints nothing runs until the operator presses Abort. Global initializers have an execution budget(see below);
- `int` overflow isn't detected, it wraps: a product of two values in um overflows above about 46 mm(46,340 um each), so divide before multiplying, or work in coarser units for a product.

#### What a program must look like
The bundled scripts follow these rules, and `Tests/host/script_checks.py` checks them on every bundled script:

- start with `M70`(save modal state) and set every mode the moves depend on before the first move, each once: `G21`(the bundled scripts are metric and use the metric getters), `G90` or `G91`, `G94`, `G40`, `G50`; a lathe script also `G7` or `G8`, one with arcs also `G17`;
- the spindle is started only if the speed parameter isn't 0: `M3 S<rpm>`(mill), `G97 M3 S<rpm>`(lathe); coolant `M8`(Flood), `M7`(Mist) or nothing, both before the first cut;
- every feed move(`G1`/`G2`/`G3`) has a positive `F` on the same line;
- the tool path starts at the current position: read it with the getters or move relative(`G91`), and never rapid into material - retract first; end with the tool out of the material, at or above the height it started from;
- end with `M72`(restore modal state), then `M9`(the bundled scripts send it whether coolant was on or not) and `M5`;
- a line of G-code may carry a comment after `;`(`println("G91; Relative mode")`) - it isn't sent to the controller.

Style: the file name says what it does with an -ing word(`Drilling.ms`, `Turning.ls`); a short comment at the top says what the script cuts, from where, and what 0 means for its parameters; short comments in the code, an empty line between logic blocks.

#### Testing a script
Add it to `LATHE` or `MILL` and to `VARIANTS` in `Tests/host/script_checks.py` - until then `structure` fails: a few parameter sets, the first one empty for the defaults. A script that reads the position also goes to `POSITION_SCRIPTS`. Then run the checks; they cover the common rules above, not the shape of what the script cuts - that needs a check of its own with mutations(`Tests/host/README.md`, "Changing a script" and "Writing a check"). To look at the program while writing, run the script by hand with `script_runner`("Running one script"); it builds under `build/host-tests/`, which is git-ignored.

Generate calls `Execute()` without compiling the script again, so global variables keep what `main()` did to them and the menu shows it: **a script must not assign to its parameters**. Work on a local copy with a name of its own instead(`int stepover = drill_stepover;` in `Drilling.ms`) - not with the name of the parameter: that compiles, but a local that hides a global is easy to misread.

#### The interpreter(`Application/Little-C.*`)
The same two files are published as a standalone project, whose `README.md` describes them in full: the language, the API, memory, the compiler, every opcode with examples, the VM. A change of `Little-C.*` belongs there too. The summary:

One class, `LittleC`, two files that need only standard headers(the same files are published as a standalone project): no DevCore, no `Result`, no dynamic memory. Lifecycle:

```
SetOutput(), SetHostFunctions()  once(GCodeGeneratorScr::Setup())
SetPgmBuffer(text, len)          clears program, globals and error
size = CalculateRequiredSize()   syntax check, counts the memory; 0 - error(optional: Compile() counts if it wasn't called)
Compile(buf, size)               compiles into buf(4-byte aligned), runs the global initializers
Get/Set/ResetGlobalVariable...   any number of times
Execute(slice)                   runs main(), any number of times; pauses when the slice is used up
Continue(slice)                  goes on with a paused run(IsRunning())
```

- **Two passes over the same code.** `CalculateRequiredSize()` compiles without writing anything; every instruction has the same size whatever a name turns out to be(local or global, user or host function, `int` or `char`), so it counts the exact bytecode without knowing names, and finds syntax errors. `Compile()` first records every function's signature(functions are called before their definition), then compiles again, resolves names through tables in the buffer and reports what needs them(undefined names, argument counts, `void` used, types). Every write is checked against the size `CalculateRequiredSize()` found: a text changed in between is "Program text changed", never a write past the buffer. A buffer smaller than that size is "Buffer too small", one not 4-byte aligned "Buffer not aligned"; out of order calls are "Program not compiled".
- **Memory.** The object is about 110 bytes. The buffer(`CalculateRequiredSize()`, 440-1020 bytes for a bundled script) holds the global values, the function and global tables, the bytecode and, last, the stack; `GCodeGeneratorScr` allocates it with `new(std::nothrow)` after the program text, and `ReleaseProgramPointer()` frees output, bytecode and text in reverse order of allocation, so the heap stays in one block. A frame(parameters, return address, caller's frame, locals - the most alive at once, sibling blocks share slots - and expression temporaries) is allocated whole when the function is entered; its size is in the function table and a call checks that it fits the end of the stack, so nothing inside a frame needs a check. The stack is the sum of all frames(no call chain without recursion has a function twice), plus `LITTLEC_RECURSION_FRAMES` frames of the largest function when the program may recurse. The stack is last in the buffer, so in the host tests AddressSanitizer catches a push past its end. While compiling the stack area holds the table of locals. The host owns the text and the buffer: they stay alive and unchanged until the next `SetPgmBuffer()` - names, comments, error lines and string literals are read from the text.
- **Bytecode** is a byte stream: one byte opcodes, operands only where needed, addresses of `LITTLEC_ADDR_TYPE`(`uint16_t`) read with `memcpy`. A string value is the text offset of its literal; escapes are decoded when it is printed. The VM is one loop with a `switch`, calls push a frame on the VM stack. Values carry no type at run time: `print()` and `println()` get a type after each value(the compiler pushes it), so they know how to print it - `%d`, `%c`, a string or `fpN`.
- **Slices**: `Execute(slice)` and `Continue(slice)` run until the end or until the slice is used up, then pause before the next instruction; `IsRunning()` tells which, 0 - no limit. With a clock(`SetClock()`, `RtosTick::GetTimeMs` on the pendant) the slice is in its ticks, without one in VM instructions. The VM counts instructions down and checks in one place, at the top of its loop, when the count is over: with a clock that is every 256 instructions(`LITTLEC_CLOCK_CHECK`; about 30-60 us on the pendant by an estimate, more if they print). A pause can happen before any instruction and keeps only the program counter, stack and frame pointers(16 bytes). `Continue()` with nothing paused is "Program not running"; `SetPgmBuffer()`, `CalculateRequiredSize()`, `Compile()`, `ResetGlobalVariableValue()` and `Execute()` end a paused run(the stack is reused). Globals may be read and set while paused.
- **Execution budget**(`LITTLEC_EXECUTION_BUDGET`, 1,000,000 instructions; 0 - no limit) - for the global initializers only, which can't pause: each gets its own, in `Compile()` and in `ResetGlobalVariableValue()`, and a runaway initializer stops with "Script execution limit exceeded". About 1 ms on a PC; on the pendant about 0.13-0.25 s by an estimate of 15-30 cycles per VM instruction(not measured on a device). For comparison, the largest job of `script_checks.py`(`large_jobs`) is about 15,000 instructions.
- **Errors**: message, line(from 1) and the line up to the position(`GetErrorLinePtr()`/`GetErrorLineLen()`, `nullptr` for an error without position, like a missing `main()`). `SetPgmBuffer()`, `CalculateRequiredSize()`, `Compile()`, `Execute()`, `Continue()` and `ResetGlobalVariableValue()` clear it, the first error of a call is kept. A runtime error keeps the address of the failing instruction and compiles once more without writing until the bytecode position reaches it: the line costs no RAM and nothing per instruction. `GCodeGeneratorScr::FormatError()` makes the message the operator sees: the message, "in line N:" and the script line up to the error, each on its own line of the message box, which holds 31 characters(`ERROR_LINE_MAX`; a longer script line shows its end, after `...`). Interpreter messages are kept within 31 characters(`script_checks.py` `error_messages`). Loading errors go into `change_box_caption_str`(80 bytes), Generate errors into the output buffer.
- **Output** goes only through the callback(`SetOutput()`): a printf format and a `va_list`, which `GCodeGeneratorScr::OutputCallback()` passes to `vsnprintf()` into the ProgramSender buffer. **Script text is always an argument(`"%s"`), never the format.** One call produces at most 100 characters(`LITTLEC_OUTPUT_MAX`; longer literals go in pieces). When the callback returns `false`(the buffer is full) the script stops with "Output aborted"; with no callback, or no buffer(while loading and on a parameter reset), the output is discarded.
- **Native stack**: the compiler recurses over the nesting of the text(`LITTLEC_NEST_DEPTH_MAX`); on the pendant up to 184 bytes a level plus about 480 bytes - about 4.2 KB at 20, measured with `-fstack-usage -fcallgraph-info=su`. A runtime error compiles on top of `Run()`, so `Execute()` reaches the same depth.
- **Adding a built-in**(a function of the language itself, in `Little-C.cpp`; one the pendant provides is a host function, below): a row in `BUILTINS` - the same fields as a host function's `HostFunctionDesc`, with an opcode instead of the function - and a `case` for that opcode in `Run()`: it takes its arguments from the stack and leaves the result in their place(an `ARGS_TYPED` one gets the count as an operand). The compiler needs nothing else. Update the built-ins table above.
- **Adding a host function**: a static callback `bool F(void* obj_ptr, const int* args, int count, int& ret)` in `GCodeGeneratorScr` and a row in `HOST_FUNCTIONS`(declared in `GCodeGeneratorScr.h` and in `Tests/host/menu.h`): `{"Name", F}` is an `int` function without arguments; the optional fields after it are the number of arguments(`LittleC::ANY_ARGS` - any), how it gets them and the result type, e.g. `{"Log", Log, LittleC::ANY_ARGS, LittleC::ARGS_TYPED, LittleC::T_VOID}`. `ARGS_VALUES` - `int`/`char` values in `args[i]`; `ARGS_TYPED` - any values with their types, `args[2 * i]` and `args[2 * i + 1]`(`LittleC::T_INT`, `T_CHAR`, `T_STR`, `T_FP1`...), like `print()`; `ARGS_STRING` - strings. A string value is read with `GetString()`(escapes decoded; it returns the whole length like `snprintf()`). The result type is `T_INT`(default), `T_CHAR`(cut to 8 bits), `T_VOID`(no value, `ret` is ignored) or `T_FP1`...`T_FP9`(only for `print()`, like `fp3()`). `false` stops the script with "Function failed". The compiler checks the number and kind of arguments and the use of the result; a host function can't have the name of a built-in or of a function in the script. Update the built-ins table above and `script_checks.py` if scripts use it.

### Program streaming (`Application/ProgramSender.*`)
A program is either in memory(`p_text`, also what a script generates) or, if it doesn't fit, streamed from the SD card line by line. Lines are sent one at a time, the next one after `ok`.

The controller executes a line long after it acknowledged it - it keeps tens of lines in its planner - so **the selection in the text box is not the place lines are taken from**. Sending has its own position(`p_send` in memory, `SDFile` on the card, `send_line` counts lines), and the selection follows the line the controller reports as executing:

- `BuildCommand()` makes the command from a program line: a `;` comment is removed(the controller only cuts it off), comments in parentheses stay(the controller handles them: `(MSG,...)` goes to the operator, plugins act on others) and `N<line>` is put **in front** - after the block delete `/` if there is one. In front, because that is the only place grblHAL takes a line number for every kind of line(flow control lines are parsed differently after the O word). Lines starting with `$`, `[` or `%` aren't g-code and go out untouched. A line with nothing left isn't sent, but it is counted: numbers are positions in the program.
- **Program start and end markers**(`mark`, `PROGRAM_START_MARKER`/`PROGRAM_END_MARKER`): Program Sender sends the line `;$PROGRAM=START` before the first line and `;$PROGRAM=END` after the last one, the end marker only when the program ended normally - never after an error or Stop. The program itself goes out as it always did, `%` lines included. A host program on USB takes the markers as program start and end and has to match the whole line. For grblHAL they are comments: `gc_normalize_block()` empties a line starting with `;` at once - answered `ok`, not even comment hooks are called. A program file can't fake them: `BuildCommand()` cuts `;` comments off and doesn't send a line with nothing left.
- **Manual tool change(M6)**: grblHAL stops reading input before it answers `ok` for M6 and reports `Tool`. The line sent after M6 waits unanswered in its buffer, so the program pauses by itself; `Tool` is a running state for Program Sender. Program Sender sends `CMD_TOOL_ACK` once per tool change, **not priority**(`SendRealTimeCmd(cmd, false)`): grblHAL puts the input received before the ack aside until cycle start and executes anything after it at once - motion gets error:40, but `M3` would start the spindle. So the ack goes after the line queued before it, and **no line is sent in `Tool`**(the line is held when `ok` for M6 comes after `Tool`). Tool change modes `$341=1..3` handle cycle start(probing, return to position) only after the ack; mode 0 doesn't need it. Recommended setups for the operator are in README.md, "Tool change (M6)".
- The program's own `N` words are removed when it is read(`StripLineNumbers()`), outside comments, `$` lines and `<names>`: two `N` words on a line are an error, and the numbers on screen would not be the ones reported.
- grblHAL reports `|Ln:n` in the status report(`$10` bit 2, on by default) for the line being executed. When nothing moves(dwell, spindle start, tool change, idle) builds since 20260126 report the last line parsed; **older ones report no number at all**, so a report without `Ln:` says nothing about whether the controller reports numbers. `GrblComm::GetLineNumber()` returns it, 0 if the last report had none. Numbers above 9999999 are refused by the controller, so such lines go without.
- Whether the selection follows the executed line is decided when Run is pressed, from `$10` bit 2(`GrblComm::IsLineNumberReportEnabled()`): `LINE_EXECUTED` if the controller reports line numbers, otherwise `LINE_SENT` - the line to be sent next, as it always did. **Do not decide it from what the reports contain or from when they arrive**: a controller may report no number while nothing moves, and while lines are sent every tick no report is "after the command" for `IsStatusReceivedAfterCmd()` - the selection sat on the first line until the planner filled up. A report without a number changes nothing. When the program has ended and the controller is idle the selection goes to the last line: the last lines without motion may never be reported. The selection never goes back.
- The number of the previous program can still be in `GrblComm` when Run is pressed. It is not used until the first numbered line is acknowledged; at that moment `ClearLineNumber()` forgets it, so any number seen later came in a report received after that `ok`, and such a report is about this program.
- Run is enabled only from the first line and only while `GrblComm::GetStatusCode()` is `Status_OK`: after `error:N` the command gate stays closed until Stop/Reset/Unlock, and the first line of the next program would fail with the old error.
- The selector tells what it shows: blue for a program in memory, red for a streamed one; filled for the executed line, a 2 pixel frame for the line to be sent next(`LINE_SENT` while running). `ProgramSender` sets it only when something changes, through `TextBox::SetSelectorColor()`/`SetSelectorFill()`: `ResetSelector()` before new text is shown, the fill when Run is pressed and when the program ends normally. The text box itself no longer picks the color.
- A streamed program is open **twice**: `SDFile` is read for sending, `p_disp_file` for the text box. Both only move forward, so there are no seeks. The second `FIL` is allocated while such a program is open - it holds a 512 byte sector buffer. A read error on it ends the following of lines and nothing else; a read error on `SDFile` stops the program. `CloseFiles()` closes both - use it, a file left open keeps one of the two `_FS_LOCK` slots.

Probe reports are parsed separately from ordinary axis status: all configured
coordinates must be finite and followed by exactly `:0]` or `:1]`. Malformed
reports invalidate freshness and success without changing cached coordinates.

## Conventions (match these when editing)

- **File-scoped singletons**: `X::GetInstance()`. Members initialized inline in the header.
- Functions return `Result` (`RESULT_OK`, `ERR_*`); check it.
- Unsigned literals get a `u` suffix (`300u`, `0u`); `nullptr` not `NULL`.
- Array sizes via the `NumberOf(arr)` macro, never a hard-coded count.
- **MISRA empty else**: required only to terminate an `if … else if` chain (Rule 15.7). A plain `if` with no `else if` does **not** need `else { ; // Do nothing - MISRA rule }` — don't add them.
- `inline` on member functions **defined in the class body with a single statement**; omitted on multi-line ones. (In-class definitions are implicitly inline; the keyword is a readability convention here.)
- Prefer a `bool` parameter with named `static constexpr bool` constants over a small enum.
- **Dense banner comments (`// ***`) precede every function — they are navigation, not decoration.** Keep the format and don't "clean them up": they are how a human scrolls a 660-line header. Scope label is `Public:`, `Private:`, or `Global:` for file-scope functions.
- Time via `RtosTick::GetTimeMs()`; tick math uses unsigned wraparound subtraction — preserve that idiom. For "has N ms passed since", use `RtosTick::CheckTimeDifferenceMs(timestamp, ms)` rather than comparing an absolute deadline, which breaks at the 49.7-day rollover.
- Comments should explain *why*. In reusable DevCore-style classes, keep them free of machine-specific units and assumptions.

## Gotchas

- **RAM is full.** `.data` + `.bss`(the 69256 byte FreeRTOS heap is in it) take all of the 128 kB above the 512 byte interrupt stack reserve(Release; Debug leaves 24 bytes). Nothing is left on purpose: newlib's own allocator(`_sbrk()`) gets nothing, so libstdc++'s exception pool `malloc()` at boot and any newlib function that allocates fail instead of taking RAM. The heap got that big because the USB CDC buffers(`APP_RX_DATA_SIZE`/`APP_TX_DATA_SIZE`) are 64 bytes: debug output over USB sends from its own buffers. Static RAM freed later should go to `configTOTAL_HEAP_SIZE` - programs are loaded into the largest free heap block. A new static member of a few hundred bytes fails at link time with `region RAM overflowed`. Allocate what is needed only in some mode(`new(std::nothrow)`), or take it from `configTOTAL_HEAP_SIZE`.
- **Don't use newlib functions that allocate memory internally**: `strtok()`, `rand()`/`srand()`, `strtod()`/`atof()`, `printf()` to stdout, `asprintf()` and the like. Their allocator isn't the FreeRTOS heap: it takes RAM between the end of `.bss` and the `_Min_Stack_Size` reserve(`_sbrk()` in `sysmem.c`), which is only a few bytes, and some newlib builds(Ubuntu's, used by the GitHub release) call `__assert_func()` -> `abort()` when it fails: the pendant freezes. STM32CubeIDE's newlib keeps that state static, so a CubeIDE build doesn't show it. Status reports are split with `GrblComm::NextField()`, Tetris has its own `Random()`. `snprintf()` into a buffer is fine.
- **Bump the version** in `Application/Version.h` (`VERSION_MAJOR/MINOR/BUILD`) for a release build — there's a literal "DON'T FORGET TO CHANGE IT" note there.
- **`Src/` and `Inc/` are CubeMX-generated** from `SmartPendant.ioc`. Regenerating overwrites HAL init / peripheral config — hand edits there are fragile. Application logic belongs in `Application/`.
- **Allocations that may fail must use `new(std::nothrow)`.** DevCore overrides global `operator new` to call `Break()` on failure, which is `bkpt #0` — a hard fault on a unit with no debugger attached. `ProgramSender` deliberately allocates the largest free block and falls back to line-by-line streaming when it can't, which only works with the nothrow form.
- Robustness matters: this parses live, sometimes noisy, UART data and reads arbitrary SD card filenames — guard string parsing (`strchr`/length math) and array bounds; malformed input must not fault.
- G-code lines are limited to **80 characters** (`TextBox::MAX_LINE_LEN`). Programs are checked at load; a longer line means the file is refused, not truncated mid-run.
- **Convert between um and 0.0001 inch only through `GrblComm::ConvertMetricToImperial()` / `ConvertImperialToMetric()`** or the `ConvertMetricToUnits()` / `ConvertUnitsToMetric()` / `ConvertUnitsToImperial()` wrappers. They round to nearest. An open-coded `* 100 / 254` truncates, and a value stored in um then comes back one count lower every time it is shown and saved in imperial.
- The status watchdog sets `grbl_state = UNKNOWN` after 300 ms without a report, but does **not** clear `grbl_mpgMode`, so `IsInControl()` stays true after a link loss.
- **Command completion must fail closed.** Watchdog recovery preserves `send_id`
  and publishes `Status_Comm_Error`; unsolicited late `ok` cannot clear it.
  ProgramSender advances only on `Status_OK`. `IsStatusReceivedAfterCmd()` is a
  freshness check, not a result check - callers test `Status_OK` themselves - and
  see `abort_id` below for which superseded IDs it answers for. Fresh means the
  last received status was **requested** after the command, not only received
  after it: grblHAL can answer a request sent before the command with a report
  made right after its `ok` and before the motion is started, with state still
  Idle. `status_req_timestamp` is the request time of the last *received*
  status, so the answer doesn't go back to false when the next status is
  requested. Publish pending
  state only after UART acceptance:
  framed writes can return `ERR_UART_BUSY` while another channel is available.
  A non-OK status closes the command gate in `ProcessMessage()`. It reopens only
  through the Stop/Reset/Unlock triple (status OK, pending cleared,
  `AbandonCmdIds()`), through `ReleaseControl()`, or automatically for
  `Status_Comm_Error` alone when the state returns from UNKNOWN. Always advance
  `send_id` when clearing, so the failed command reads
  `Status_Next_Cmd_Executed`, never OK.
  **`abort_id` separates "superseded" from "abandoned".** A command that later
  ones have superseded reads `Status_Next_Cmd_Executed` whether they really were
  sent one after another - each only after the previous was acknowledged OK - or
  the queue was given up on. `IsStatusReceivedAfterCmd()` answers "was a status
  report requested after it was sent" for the first kind only, using
  `cmd_tx_timestamp` of the newest sent command (never earlier than this one's);
  that is how a caller that queued several commands can still ask about the
  first. IDs below `abort_id` are never reported. Keep it that way: **never write
  `send_id` outside the transmit path in `ProcessMessage()`** - move it past
  everything with `AbandonCmdIds()` (Stop/Reset/Unlock, `ReleaseControl()`, the
  `ParseState()` recovery) and drop a command that is not sent with
  `DropCmd()`; both write `abort_id` before `send_id`. **Both must be called
  with `mutex` locked** - they run in two tasks(Stop/Reset/Unlock/
  `ReleaseControl()` come from the UI task) and `abort_id` is checked and
  written in two steps. The mutex is not recursive: the callers lock it, and
  two of them hold it already(`ParseState()` runs under the lock taken in
  `PollSerial()`, the write-failure path in `ProcessMessage()` under its own).
  `IsStatusReceivedAfterCmd()` reads under the same lock. Do not add a branch that
  reads `Status_Next_Cmd_Executed` as success. Covered by
  `status_after_cmd_tests()` in `Tests/host/regression.cpp`.
  **A closed gate discards every command, not just program lines.** The `else`
  branch in `ProcessMessage()` drops the message and sets `send_id` to its ID,
  so MPG jog dies too - the handwheel turns and the machine does not move. The
  automatic reopen only fires on the UNKNOWN-to-known transition, so it covers
  the status watchdog but **not** the two paths that leave the state known:
  a failed `uart->Write()`, and `ASCII_NAK` from `FramedUart`. Those hold the
  gate shut until the operator uses Stop/Reset/Unlock. That is deliberate for
  a lost g-code line, whose delivery is genuinely uncertain; just be aware the
  only feedback is `status_str` reading "Comm Error" (`Application.cpp`
  refreshes it every tick) - `grbl_changed.error` is set in three places and
  read nowhere.

### Invariants nothing enforces

Break any of these and it still compiles.

- **`FramedUart::RESYNC_MARKER` == `GrblComm::ASCII_CAN`** (both 0x18) and **`FramedUart::CMD_LOST_MARKER` == `GrblComm::ASCII_NAK`** (both 0x15). They can't share a header — the transport must not know its reader.
- **The wire format block at the top of `FramedUart.h` is a COPY** of the plugin's `mpg_transport.h` (constants, frame type enum, CRC, frame builder). The pendant can't include a grblHAL header, so nothing checks they agree. Names are deliberately identical so the block can be diffed; expected differences are house formatting only. The host conformance suite checks the CRC and frame vectors from `PROTOCOL.md`, which catches a real divergence.
- **Statistics counters must stay `uint32_t`.** `SettingsScr` reads them from the Application task while the comm task writes them, without a lock — safe only because a 32-bit aligned word loads and stores atomically on this core.
- **Rows of a Settings tab must follow the values of `NVM::Parameters` one by one**, from the first setting of the tab(`TX_CONTROL`, `MPG_MATCH_SPEED_LIMITS`, `PROBE_SEARCH_FEED`). `SettingsScr` turns the menu row and the value box ID into a setting by adding that offset; a row that doesn't match its value silently edits another setting. `DirectControlScr` reads `MPG_*_FEED_1 + i` the same way, so the four feeds of each system must stay consecutive.
- **The value of an `NVM::Parameters` entry is the ID stored in EEPROM.** Change it, or give the value of a deleted entry to a new one, and the setting reads what was stored for another meaning. Two entries with one value aren't caught: `GetValue()`/`SetValue()` find the first one, so on every boot the second one's default is written over the first one's value.
- **`GrblComm::msg_t::cmd[]` must not exceed the transport's maximum payload.** At 128 there is exactly one byte of margin. Grow it and long commands are silently dropped in framed mode — `Write()` returns `ERR_BAD_PARAMETER`, which `ProcessMessage()` does not re-queue — while plain mode keeps working.
- **`Menu` passes row 0 as `(void*)0`, which is `nullptr`.** Adding an `if(ptr != nullptr)` guard to a menu callback silently disables the first row.
