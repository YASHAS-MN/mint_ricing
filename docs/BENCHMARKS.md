# Measurements from the owner's laptop

Ryzen 5 5600H (12 logical CPUs), 7.09 GiB usable RAM, Radeon iGPU + RTX 3050.
Linux Mint / Hyprland 0.53.3. Measurements are separate samples, not a
controlled whole-desktop comparison.

| Process | PSS MiB |
| --- | ---: |
| Hyprland (earlier snapshot) | 102.55 |
| Noctalia (earlier snapshot) | 125.85 |
| Dial | 4.73 |
| Level daemon (before charger enhancement) | 6.94 |
| Original Python monitor | 35.95 |
| Native C monitor (60-second mean) | 3.44 |

The observed monitor PSS is about 90.4% lower. Native CPU averaged 0.20% of
one logical core (0.0167% of the total machine); the earlier Python sample
averaged 0.30% of one core. These are not repeated paired trials. PSS apportions
shared memory and is distinct from RSS and total system use. PhoneBox is not
part of this repository or these comparisons. No separate charger-daemon
benchmark or Atlas memory measurement has been recorded.

## Boot
| Theme | Firmware | Loader | Kernel | Userspace | Total |
| --- | ---: | ---: | ---: | ---: | ---: |
| Stock | 5.124 | 7.858 | 2.883 | 8.240 | 24.106 |
| Animated V5 | 7.197 | 4.834 | 2.678 | 8.214 | 22.926 |
| Static V6 | 5.117 | 13.295 | 2.578 | 8.022 | 29.013 |

Seconds from systemd-analyze; loader variation dominates, so no boot time
speedup or regression is established. V6 has no intentional wait or animation
and was boot-tested by the owner. The brief double splash flash persists at
the display handoff. This is not a guarantee of identical behavior elsewhere.
