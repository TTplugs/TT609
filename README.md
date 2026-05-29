WIP

# TT609

TT609 is a no-GUI LV2 stereo compressor/limiter inspired by the Neve 33609/N topology.

Current fidelity-oriented model:
- Compressor + limiter in series
- Program-dependent auto recovery (`a1`, `a2`) with dual-stage envelope
- 33609-style attack/recovery timing families
- Slow compressor attack sidechain behavior with additional 100 Hz HPF
- Diode-style nonlinearity and dynamic color

## Build (ARM64 VM)

```bash
make clean
make
make check
```

## S2400 Deploy

```bash
scp -r TT609.lv2 root@[IP]:/path/to/lv2/
```

## Port List (Exact Order)

1. `0`  `in_l` (audio in L)
2. `1`  `in_r` (audio in R)
3. `2`  `out_l` (audio out L)
4. `3`  `out_r` (audio out R)
5. `4`  `input_trim_db` (-18..18 dB)
6. `5`  `comp_threshold_dbu` (-20..10 dBu, 2 dB quantized)
7. `6`  `comp_ratio_mode` (0..4 => 1.5:1, 2:1, 3:1, 4:1, 6:1)
8. `7`  `comp_attack_mode` (0 slow 6 ms, 1 fast 3 ms)
9. `8`  `comp_release_mode` (0..5 => 100, 400, 800, 1500, a1, a2)
10. `9`  `comp_makeup_db` (0..20 dB, 2 dB quantized)
11. `10` `limit_threshold_dbu` (4..15 dBu, 0.5 dB quantized)
12. `11` `limit_release_mode` (0..5 => 50, 100, 200, 800, a1, a2)
13. `12` `sc_hpf_hz` (20..220 Hz)
14. `13` `stereo_link` (0..1)
15. `14` `drive` (0..1)
16. `15` `mix` (0..1)
17. `16` `output_trim_db` (-18..18 dB)
18. `17` `comp_enable` (0/1)
19. `18` `limit_enable` (0/1)
20. `19` `limit_attack_mode` (0 slow 4 ms, 1 fast 2 ms)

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
