# Noctalia settings we changed

Only these, not the whole settings file. Noctalia v5.8.0, set with `noctalia msg config-set <key> <value>`.

| Key | Value | Before | Why |
| --- | --- | --- | --- |
| `wallpaper.transition` | `["disc"]` | twelve random ones | one calm circle, always the same |
| `wallpaper.transition_duration` | `700` | `1500` | quick, not showy |
| `wallpaper.automation.recursive` | `true` | `false` | the 15 minute change also picks from subfolders |
| `osd.kinds.volume_output`, `osd.kinds.brightness` | `false` | `true` | the compass shows these; written by `magellan-level/on.sh`, restored by `off.sh` |
| the keys in `config/magellan-panels/look.tsv`, and the colour scheme | see the file | saved to `before.json` | violet bar and popups; written by `magellan-panels/on.sh`, restored by `off.sh` |
| `lockscreen`, `lockscreen_widgets` | written by `magellan-lock/on.sh` | saved to `before.toml` | compass on the lock screen; `off.sh` puts the old one back |
