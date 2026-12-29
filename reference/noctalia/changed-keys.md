# Noctalia settings we changed

Only these, not the whole settings file. Noctalia v5.8.0, set with `noctalia msg config-set <key> <value>`.

| Key | Value | Before | Why |
| --- | --- | --- | --- |
| `wallpaper.transition` | `["disc"]` | twelve random ones | one calm circle, always the same |
| `wallpaper.transition_duration` | `700` | `1500` | quick, not showy |
| `wallpaper.automation.recursive` | `true` | `false` | the 15 minute change also picks from subfolders |
| `lockscreen`, `lockscreen_widgets` | written by `magellan-lock/on.sh` | saved to `before.toml` | compass on the lock screen; `off.sh` puts the old one back |
