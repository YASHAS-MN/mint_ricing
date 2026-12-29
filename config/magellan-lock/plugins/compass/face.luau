-- Ticks and the daylight arc. A new drawing every ten days.
function update()
  local k = math.floor((tonumber(os.date("%j")) - 1) / 10)
  desktopWidget.render(ui.image({ path = string.format("%s/img/face-%02d.png", noctalia.pluginDir(), k), width = 525, height = 525 }))
end
noctalia.setUpdateInterval(60000)
update()
