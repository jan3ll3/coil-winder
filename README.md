# RAMPS Coil Winder

A standalone, two-axis coil winder built around an Arduino Mega 2560 and RAMPS 1.4. The knob controls the spindle while a motorized wire guide lays each layer across the coil. Set the turn count, winding width, and wire pitch on the 128×64 display, then wind without a computer attached.

[Parts list](docs/bom/project_bom_corrected_costs.xlsx) · [Assembly and print files](cad/README.md) · [Wiring](#wiring) · [Build and upload](#build-and-upload) · [First run](#first-run) · [Winding a coil](#winding-a-coil)

[![Isometric CAD render of the coil winder showing the spool supports, wire tensioner, traverse, and spindle mount](cad/previews/coil-winder-assembly.png)](cad/previews/coil-winder-assembly.png)

*Mechanical layout rendered from the [STEP assembly](cad/step/coil-winder-assembly.step).*

## What’s included

| Item | Where to find it |
| --- | --- |
| Bill of materials with quantities, supplier links, and estimated costs | [Excel BOM](docs/bom/project_bom_corrected_costs.xlsx) |
| Complete mechanical assembly in STEP format | [Coil winder assembly](cad/step/coil-winder-assembly.step) |
| Eight printable STL designs, with quantities, dimensions, and mesh checks | [CAD and print guide](cad/README.md) |
| Firmware for the Mega 2560, RAMPS 1.4, and RepRapDiscount-compatible full-graphic LCD | [Firmware source](src/) · [PlatformIO configuration](platformio.ini) |

### Printed parts

| Spool holder, part 1 | Spool holder, part 2 | Stepper holder | Bearing holders |
| --- | --- | --- | --- |
| [![Spool holder, part 1](cad/previews/spool-holder-part-1.png)](cad/stl/spool-holder-part-1.stl) | [![Spool holder, part 2](cad/previews/spool-holder-part-2.png)](cad/stl/spool-holder-part-2.stl) | [![Stepper holder](cad/previews/stepper-holder.png)](cad/stl/stepper-holder.stl) | [![Sweep bearing holders](cad/previews/sweep-bearing-holders.png)](cad/stl/sweep-bearing-holders.stl) |
| **Tensioner arm** | **Tensioner base** | **Spacer** | **Pool fitting (print 2)** |
| [![Tensioner arm](cad/previews/tensioner-arm.png)](cad/stl/tensioner-arm.stl) | [![Tensioner base](cad/previews/tensioner-base.png)](cad/stl/tensioner-base.stl) | [![Spacer](cad/previews/spacer.png)](cad/stl/spacer.stl) | [![Pool fitting](cad/previews/pool-fitting-2x.png)](cad/stl/pool-fitting-2x.stl) |

Select a part to open its STL, or see the [full-size parts sheet](cad/previews/printed-parts-overview.png) for dimensions and print quantities.

## Controls at a glance

| Control | What it does |
| --- | --- |
| Turn the knob on the winding screen | Adjust the spindle setpoint in 5 RPM steps. Positive winds forward and negative unwinds. |
| Press the knob | Stop both motors. The motion timer reads the button directly, independently of screen refresh. |
| Hold the knob while stopped | Open the main menu after about ¾ second. |
| Reach the target | The spindle ramps down, stops at the target step, and beeps. The count stays on screen. Turn the knob again to add or remove turns manually. |

## Wiring

| Function | RAMPS connection | Mega pins |
| --- | --- | --- |
| Wire guide (traverse) | **X** stepper socket | STEP 54 · DIR 55 · ENABLE 38 |
| Coil spindle | **Y** stepper socket | STEP 60 · DIR 61 · ENABLE 56 |
| 12864 full-graphic LCD and knob | Smart adapter, **EXP1** and **EXP2** | Standard RAMPS smart-adapter mapping |

Install the two stepper drivers in the X and Y positions. Match each module’s pin labels to the board and set its microstep jumpers with power off. Set the driver current limit for each motor before a loaded test.

> Disconnect power before inserting or removing a driver or motor connector. Verify the LCD cable orientation and the adapter’s 5 V and GND pins, especially with clone adapters.

Both stepper drivers are enabled at boot to hold position. The firmware leaves the RAMPS heater outputs off.

## Build and upload

Install [PlatformIO](https://platformio.org/), connect the Mega over USB, and run these commands from the project folder:

```sh
pio run
pio run --target upload
```

The default environment is `megaatmega2560`. PlatformIO installs [U8g2](https://github.com/olikraus/u8g2) for the ST7920 display. To check for the `Coil winder ready` startup message, open the serial monitor at 115200 baud:

```sh
pio device monitor --baud 115200
```

## First run

1. **Check X direction.** Start with the guide near the middle of the slide. On the wizard’s direction screen, turn the knob to command a 10 mm move. A clockwise turn should move the guide right. Tap to reverse the direction or hold to continue when it’s correct.
2. **Set the slide travel.** Use the wizard to jog to the left and right limits. The saved travel caps the coil width you can enter.
3. **Check Y direction and rotation.** Confirm that clockwise winds forward. On the one-turn screen, mark the spindle and turn the knob one detent. Tap to switch between **1600** and **3200 steps/rev** until the mark makes exactly one revolution. Hold to confirm.
4. **Set the coil’s left edge.** Open **Prepare / Move → Move X**, jog the guide to the start of the coil, and select **Set X home**. The guide has no home switch, so set this reference again after a reset or power cycle.

The wizard opens on first boot and is also available under **Configuration → Setup wizard**. Use **Configuration → X steps/mm** if the 10 mm test needs correction, then rerun the travel setup with the corrected value.

## Winding a coil

1. Open **New winding job**. Enter target turns, coil width, pitch, pitch trim, edge dwell, maximum RPM, and ramp rate. For the target, each press advances the step size from **10,000 → 1,000 → 100 → 10 → 1**.
2. Review the summary and press **Save**. The setup screens are silent and saving leaves the motors stopped.
3. Select **Run saved job** to zero the turn count, arm the target, and re-enable synchronized traverse. The winding screen opens at **0 RPM**.
4. Turn the knob to start winding. The spindle ramps to the set speed, and the guide moves by the configured pitch per spindle revolution. It reverses at each edge of the coil.

Use the outside diameter of the insulated wire as a starting pitch for close-packed turns. **Pitch trim** makes small packing corrections and **Edge dwell** lets the spindle make extra turns at each edge before the guide reverses. **Prepare / Move → Job geometry** shows effective pitch and estimated turns per layer and layer count.

### Adjusting the guide mid-job

Stop the spindle, then hold the knob and open **Prepare / Move**.

| Menu item | What it does |
| --- | --- |
| **Move X** | Jog the wire guide with the knob. |
| **Set X home** | Use the current guide position as the coil’s left edge. The wind count and armed target are preserved. |
| **Baby step X** | Shift the guide and both winding edges by about 0.05 mm per click, depending on X calibration. Coil width, wind count, and target are preserved. |
| **Traverse ON/OFF** | Temporarily pause synchronized X movement while the spindle can still turn. Use this to check alignment. **Run saved job** switches traverse back on. |
| **Reset wind count** | Zero the turn counter. |
| **Job geometry** | Review the saved width, effective pitch, and estimated layers. |

To resume the current job after an alignment change, use **Back** to return to the winding screen and turn the knob. **Run saved job** starts a fresh count.

### Calibration reference

The stock firmware uses **1600 X steps/mm** as a starting point based on the measured slide travel. Recheck it on your own machine with the wizard’s 10 mm move:

```text
corrected X steps/mm = current X steps/mm × 10.00 / measured travel in mm
```

For a 1.8° motor with 200 full steps per revolution, 1/8 microstepping gives 1600 steps/rev and 1/16 gives 3200 steps/rev. For a direct-drive spindle, that value is **Y steps/rev**. For a direct-drive lead screw, divide the value by the screw lead in mm/rev to get **X steps/mm**. Measure the resulting travel and rotation to confirm both values.

<details>
<summary>Geometry and speed formulas</summary>

```text
effective pitch  = nominal pitch × (1 + pitch trim % / 100)
turns per layer  = coil width / effective pitch + edge dwell turns
estimated layers = target turns / turns per layer
spindle RPM cap  = 18,000 × 60 / Y steps per revolution
```

The firmware uses the lower of the configured maximum RPM and the step-rate cap. At 3200 steps/rev, the step-rate cap is 337.5 RPM.

</details>

## Hardware notes

- X travel limits are software-only. Confirm that the winding edges have clearance after setting home or applying an offset.
- The turn count comes from commanded steps. A slipped or stalled spindle has no feedback. The target uses the absolute turn count, so it can be reached in either direction.
- The ST7920 display uses a physical contrast trimmer. If the backlight changes brightness, check the 5 V supply and EXP cable orientation. If pixels smear or accumulate, check the ribbon connections and try shorter cables.
