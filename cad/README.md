# Coil winder CAD package

This directory contains the editable assembly source and the current
print-ready mesh exports for the coil winder. The source files supplied for this
package are preserved byte-for-byte; repository filenames were normalized for
portable links and command-line use.

![Printed coil-winder parts](previews/printed-parts-overview.png)

## Editable assembly

[`step/coil-winder-assembly.step`](step/coil-winder-assembly.step) is the master
assembly interchange file. It is an Autodesk Translation Framework AP214 STEP
export using millimetres, generated on 2026-08-11. Use it to inspect fit,
placement, and design intent or as the starting point for editable derivatives.

## Printable parts

STL files do not store units, so import these as **millimetres**. Dimensions are
axis-aligned mesh bounds, not recommended print orientations.

| Repository file | Qty. | Approximate bounds (mm) | Triangles | Mesh check |
| --- | ---: | ---: | ---: | --- |
| [`pool-fitting-2x.stl`](stl/pool-fitting-2x.stl) | 2 | 25.49 × 7.18 × 25.49 | 990 | Watertight, 1 shell |
| [`spool-holder-part-1.stl`](stl/spool-holder-part-1.stl) | 1 | 52.06 × 67.43 × 49.99 | 1,024 | Watertight, 1 shell |
| [`spool-holder-part-2.stl`](stl/spool-holder-part-2.stl) | 1 | 58.06 × 47.00 × 50.00 | 1,084 | Watertight, 1 shell |
| [`spacer.stl`](stl/spacer.stl) | 1 | 6.17 × 2.00 × 6.17 | 712 | Watertight, 1 shell |
| [`tensioner-arm.stl`](stl/tensioner-arm.stl) | 1 | 70.41 × 6.00 × 35.79 | 2,846 | Watertight, 1 shell |
| [`tensioner-base.stl`](stl/tensioner-base.stl) | 1 | 67.06 × 34.34 × 39.44 | 3,802 | Watertight, 1 shell |
| [`sweep-bearing-holders.stl`](stl/sweep-bearing-holders.stl) | 1 | 37.67 × 30.00 × 38.29 | 5,234 | Watertight, 1 shell |
| [`stepper-holder.stl`](stl/stepper-holder.stl) | 1 | 74.00 × 55.00 × 89.84 | 8,230 | Watertight, 1 shell |

The detailed machine-readable results and SHA-256 hashes are in
[`mesh-metadata.json`](mesh-metadata.json). The watertight result is an
edge-topology check; always preview the final toolpaths in a slicer before
printing. [`CHECKSUMS.sha256`](CHECKSUMS.sha256) covers the STEP assembly and all
eight STL exports so downloaded files can be verified independently.

## Source filename map

| Supplied filename | Repository filename |
| --- | --- |
| `coil winder assembly.step` | `step/coil-winder-assembly.step` |
| `2x_poolfitting.stl` | `stl/pool-fitting-2x.stl` |
| `spoolholder-pt1.stl` | `stl/spool-holder-part-1.stl` |
| `spoolholder-pt2.stl` | `stl/spool-holder-part-2.stl` |
| `Spacer.stl` | `stl/spacer.stl` |
| `tensioner-arm.stl` | `stl/tensioner-arm.stl` |
| `tensioner-base.stl` | `stl/tensioner-base.stl` |
| `sweep-bearing-holders.stl` | `stl/sweep-bearing-holders.stl` |
| `stepper holder.stl` | `stl/stepper-holder.stl` |

## Printing and publishing checklist

- Confirm print orientation, support use, layer height, walls/infill, and
  material with a slicer test; those settings are not encoded in STL files.
- Test bearing, shaft, screw, and press-fit features before committing to a
  complete set. Printer and material shrinkage can change functional fits.
- The BOM links two additional externally designed enclosure models. Their
  files are not duplicated here; retain each designer's attribution and license
  if those models are redistributed.
- The ownership and redistribution license for this CAD package still need to
  be stated before publishing the repository as a reusable open-hardware design.
