-- The gold needle: one turn a day, 6 AM at the top, like the dial on the home screen.
function update()
  local t = os.date("*t")
  desktopWidget.render(ui.image({ path = noctalia.pluginDir() .. "/img/needle.png", width = 525, height = 525, rotation = (t.hour + t.min / 60 - 6) * 15 }))
end
noctalia.setUpdateInterval(20000)
update()
