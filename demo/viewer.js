'use strict';
const $ = (id) => document.getElementById(id);

const initial = [
  ['Plinth', 0, 0, 0, 6.6, 3],
  ['West column', -1.95, 0.56, 0.8, 0.8, 2],
  ['West satellite', -1.95, 1.88, 0.8, 0.82, 1],
  ['Central column', 0, 1.05, -0.65, 1.5, 2],
  ['Meridian', 0, 3.54, -0.65, 1.6, 1],
  ['East column', 1.8, 0.72, 1.43, 1.03, 2],
  ['East satellite', 1.8, 2.52, 1.43, 1.14, 1],
];
const canvas = $('view'),
  ctx = canvas.getContext('2d');
const fields = ['X', 'Y', 'Z', 'Scale'];
let entities, chosen;
const historyBack = [], historyForward = [];
function snapshot() {
  return { entities: entities.map(row => row.slice()), chosen, orbit: $('orbit').value };
}
function updateButtons() {
  $('undo').disabled = historyBack.length === 0;
  $('redo').disabled = historyForward.length === 0;
}
function remember() {
  historyBack.push(snapshot());
  if (historyBack.length > 50) historyBack.shift();
  historyForward.length = 0;
  updateButtons();
}
function restore(from, to) {
  if (!from.length) return;
  to.push(snapshot());
  const state = from.pop();
  entities = state.entities;
  $('orbit').value = state.orbit;
  select(state.chosen);
  updateButtons();
}
$('undo').onclick = () => restore(historyBack, historyForward);
$('redo').onclick = () => restore(historyForward, historyBack);
function serialize() {
  const lines = entities.map(([name, x, y, z, s, type]) =>
    [JSON.stringify(name), x, y, z, 0, s, s, s, type, 0, type === 3 ? 2 : 0].join(' '),
  );
  return ['MGE_SCENE 1', lines.length, ...lines, ''].join('\n');
}
function render() {
  const w = canvas.clientWidth,
    h = canvas.clientHeight,
    d = Math.min(devicePixelRatio, 2);
  canvas.width = w * d;
  canvas.height = h * d;
  ctx.setTransform(d, 0, 0, d, 0, 0);
  const a = (Number($('orbit').value) * Math.PI) / 180,
    u = Math.min(w / 10.1, h / 8.2);
  $('deg').textContent = $('orbit').value + '°';
  const point = (x, y, z) => [
    w / 2 + u * (x * Math.cos(a) - z * Math.sin(a)),
    h * 0.665 + u * ((x * Math.sin(a) + z * Math.cos(a)) * 0.46 - y * 0.888),
  ];
  const ellipse = (x, y, r, k, c) => {
    ctx.beginPath();
    ctx.ellipse(x, y, r, r * k, 0, 0, Math.PI * 2);
    ctx.fillStyle = c;
    ctx.fill();
  };
  const [_, fx, fy, fz, span] = entities[0],
    s = span / 2;
  for (let x = 0; x < 12; x++)
    for (let z = 0; z < 12; z++) {
      ctx.beginPath();
      for (const [i, j] of [
        [0, 0],
        [1, 0],
        [1, 1],
        [0, 1],
      ])
        ctx.lineTo(...point(fx - s + (span * (x + i)) / 12, fy, fz - s + (span * (z + j)) / 12));
      ctx.closePath();
      ctx.fillStyle = (x + z) % 2 ? '#314257' : '#354960';
      ctx.fill();
      ctx.strokeStyle = '#54739266';
      ctx.stroke();
    }
  for (const [, x, , z, scale, type] of entities.slice(1))
    if (type === 2) {
      const [l, t] = point(x, fy, z);
      ellipse(l, t, scale * u * 0.88, 0.39, '#0e1a2e66');
    }
  const depth = ([, x, y, z]) => x * Math.sin(a) + z * Math.cos(a) + y * 0.3;
  for (const obj of entities.slice(1).sort((a, b) => depth(a) - depth(b))) {
    const [, x, y, z, scale, type] = obj,
      [l, t] = point(x, y, z),
      i = entities.indexOf(obj),
      r = u * scale * (type === 1 ? 0.6 : 0.5);
    if (type === 1) {
      const g = ctx.createRadialGradient(l - r * 0.35, t - r * 0.5, 0.02 * r, l, t, r);
      const palette =
        i === 4
          ? ['#fffad9', '#ffd791', '#ed773c', '#692f32']
          : ['#fcffff', '#83d9fe', '#4888ce', '#20395b'];
      [0, 0.28, 0.7, 1].forEach((stop, j) => g.addColorStop(stop, palette[j]));
      ellipse(l, t, r, 1, g);
    } else {
      const k = u * scale * 0.7 * 0.888,
        g = ctx.createLinearGradient(l - r, t, l + r, t);
      g.addColorStop(0, '#2d5366');
      g.addColorStop(0.24, '#7ababd');
      g.addColorStop(0.72, '#183b4e');
      g.addColorStop(1, '#3b7284');
      ellipse(l, t + k, r, 0.46, g);
      ctx.fillStyle = g;
      ctx.fillRect(l - r, t - k, 2 * r, k * 2);
      ellipse(l, t - k, r, 0.46, '#9bced1');
    }
  }
  const [, x, y, z, scale, type] = entities[chosen],
    [l, t] = point(x, y, z);
  ctx.strokeStyle = '#ffcb85';
  ctx.lineWidth = 1.6;
  ctx.beginPath();
  ctx.ellipse(
    l,
    t,
    type === 3 ? scale * u * 0.56 : scale * u * 0.69 + 5,
    type === 3 ? scale * u * 0.25 : scale * u * (type === 1 ? 0.69 : 0.93) + 5,
    0,
    0,
    2 * Math.PI,
  );
  ctx.stroke();
  $('text').textContent = serialize();
}
function select(i) {
  chosen = i;
  [...$('nodes').children].forEach((b, j) => b.setAttribute('aria-pressed', String(j === i)));
  $('sliders').replaceChildren();
  fields.forEach((name, j) => {
    const label = document.createElement('label'),
      input = document.createElement('input'),
      out = document.createElement('output');
    input.type = 'range';
    input.min = j === 3 ? 0.2 : j === 1 ? 0 : -3;
    input.max = j === 3 ? (i === 0 ? 7 : 2) : j === 1 ? 4 : 3;
    input.step = 0.01;
    input.value = entities[i][j + 1];
    out.value = Number(input.value).toFixed(2);
    let editing = false;
    input.onchange = () => { editing = false; };
    input.oninput = () => {
      if (!editing) remember();
      editing = true;
      entities[i][j + 1] = +input.value;
      out.value = (+input.value).toFixed(2);
      render();
    };
    label.append(name, input, out);
    $('sliders').append(label);
  });
  render();
}
initial.forEach(([name, , , , , type], i) => {
  const b = document.createElement('button');
  b.textContent = ['◇', '●', '◉', '▱'][type] + '   ' + name;
  b.onclick = () => select(i);
  $('nodes').append(b);
});
$('reset').onclick = () => {
  if (entities) remember();
  entities = initial.map((r) => r.slice());
  $('orbit').value = 28;
  select(4);
};
$('save').onclick = () => {
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([serialize()], { type: 'text/plain' }));
  a.download = 'Observatory.arcscene';
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
};
$('orbit').oninput = render;
$('reset').click();
new ResizeObserver(render).observe(canvas);
