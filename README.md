WIP

# TT609

TT609 is a no-GUI LV2 stereo dynamics processor inspired by the Neve 33609 workflow:
- compressor stage + limiter stage in series
- diode-style saturation color
- stereo link, sidechain HPF, wet/dry mix

## Build (ARM64 VM)

```bash
make clean
make
make check
```

## Deploy to S2400

```bash
scp -r TT609.lv2 root@[IP]:/path/to/lv2/
```

## Port List (Exact Order)

1. `0`  `in_l` (audio in L)
2. `1`  `in_r` (audio in R)
3. `2`  `out_l` (audio out L)
4. `3`  `out_r` (audio out R)
5. `4`  `input_trim_db` (-18..18 dB)
6. `5`  `comp_threshold_db` (-40..0 dB)
7. `6`  `comp_ratio_mode` (0..4 => 1.5:1..6:1)
8. `7`  `comp_attack_mode` (0 slow, 1 fast)
9. `8`  `comp_release_mode` (0..4; 4 auto)
10. `9`  `comp_makeup_db` (0..24 dB)
11. `10` `limit_threshold_db` (-12..12 dB)
12. `11` `limit_release_mode` (0..4; 4 auto)
13. `12` `sc_hpf_hz` (20..220 Hz)
14. `13` `stereo_link` (0..1)
15. `14` `drive` (0..1)
16. `15` `mix` (0..1)
17. `16` `output_trim_db` (-18..18 dB)
18. `17` `comp_enable` (0/1)
19. `18` `limit_enable` (0/1)

## Initial Presets (Manual)

- Clean Bus Glue:
  - `comp_ratio_mode=1`, `comp_threshold_db=-16`, `comp_makeup_db=1.5`
  - `limit_threshold_db=3`, `drive=0.20`, `mix=1.0`
- Punch Bus:
  - `comp_ratio_mode=2`, `comp_attack_mode=0`, `comp_release_mode=2`
  - `comp_threshold_db=-12`, `drive=0.35`, `limit_threshold_db=0`
- Dense Smash:
  - `comp_ratio_mode=4`, `comp_attack_mode=1`, `comp_release_mode=4`
  - `comp_threshold_db=-24`, `drive=0.60`, `limit_threshold_db=-5`
