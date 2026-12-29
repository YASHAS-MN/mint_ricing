-- Weekday, time and date.
local shown = ""
function update()
  local now = os.date("%A|%H:%M|%d %B")
  if now == shown then return end
  shown = now
  local day, time, date = now:match("(.-)|(.-)|(.+)")
  desktopWidget.render(ui.column({ align = "center", gap = 2 }, {
    ui.label({ text = day:upper(), fontSize = 15, fontFamily = "Zekton", fontWeight = "bold", color = "#8CC9FF" }),
    ui.label({ text = time, fontSize = 44, fontFamily = "Zekton", fontWeight = "bold", color = "#FFBA6B" }),
    ui.label({ text = date:gsub("^0", ""), fontSize = 14, fontFamily = "Zekton", fontWeight = "bold", color = "#CCD6E6" }),
  }))
end
noctalia.setUpdateInterval(1000)
update()
