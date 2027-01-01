# TT609 · LV2 for S2400

Stereo compressor and limiter inspired by the 33609, with dual-stage automatic recovery, a direct dry path and smooth switching.

[Panel and listening guide](docs/TT609.md) · [R1 measurements](docs/TT609-resultados.txt)

> The dynamics response has changed. Check saved settings on a copy of your project.

## Build and install

On ARM64 Linux, install GNU Make, GCC, G++, pkg-config and the LV2 development headers. Run the following command from a clean checkout.

```sh
make -j1 all
```

The `.lv2` folders are in the project root. Copy each complete plugin folder to the card’s plugin directory, including the `.so` library, `manifest.ttl` and the other `.ttl` file. Move previous versions outside the scan path to avoid duplicate URIs. Rescan the plugins and start at low volume.

## Verification

The R1 ARM64 builds were tested under QEMU at 44.1 and 48 kHz. See the listening guides for settings and measurements. The panel, sound and CPU load still need checking on a physical S2400.

## Starting Presets (Manual)

- Bus Glue A:
  - `comp_ratio_mode=1`, `comp_attack_mode=0`, `comp_release_mode=2`
  - `comp_threshold_dbu=-10`, `comp_makeup_db=2`
  - `limit_attack_mode=0`, `limit_release_mode=2`, `limit_threshold_dbu=10`
- Punch B:
  - `comp_ratio_mode=2`, `comp_attack_mode=1`, `comp_release_mode=1`
  - `comp_threshold_dbu=-12`, `comp_makeup_db=4`
  - `limit_attack_mode=1`, `limit_release_mode=1`, `limit_threshold_dbu=8`
- Dense C:
  - `comp_ratio_mode=4`, `comp_attack_mode=1`, `comp_release_mode=5`
  - `comp_threshold_dbu=-16`, `comp_makeup_db=6`
  - `limit_attack_mode=1`, `limit_release_mode=4`, `limit_threshold_dbu=6`

[Previous README](https://github.com/TTplugs/TT609/blob/e67a02eb016c61a066db285b9e12f3bbf5c52ef7/README.md)
