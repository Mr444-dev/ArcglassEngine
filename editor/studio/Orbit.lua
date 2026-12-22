-- Run on Meridian or Solstice. Positions are offsets from the imported mesh.
function update(t, dt)
    glow("Power bus", 3 + 2 * math.sin(t * 2))
    glow("Lens rim", 4 + 3 * math.cos(t * 1.5))
    rotate("Azimuth hoop 03", 0, 12 * math.sin(t), 0)
    rotate("Azimuth hoop 01", 0, -18 * math.sin(t), 0)
end
