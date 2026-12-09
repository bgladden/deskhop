const mgmtReportId = 6;
var device;

const packetType = {
  keyboardReportMsg: 1, mouseReportMsg: 2, outputSelectMsg: 3, firmwareUpgradeMsg: 4, switchLockMsg: 7,
  syncBordersMsg: 8, flashLedMsg: 9, wipeConfigMsg: 10, readConfigMsg: 16, writeConfigMsg: 17, saveConfigMsg: 18,
  rebootMsg: 19, getValMsg: 20, setValMsg: 21, getValAllMsg: 22, proxyPacketMsg: 23
};

function calcChecksum(report) {
  let checksum = 0;
  for (let i = 3; i < 11; i++)
    checksum ^= report[i];

  return checksum;
}

async function sendReport(type, payload = [], sendBoth = false) {
  if (!device || !device.opened)
    return;

  /* First send this one, if the first one gets e.g. rebooted */
  if (sendBoth) {
    var reportProxy = makeReport(type, payload, true);
    await device.sendReport(mgmtReportId, reportProxy);
    }

    var report = makeReport(type, payload, false);
    await device.sendReport(mgmtReportId, report);
}

function makeReport(type, payload, proxy=false) {
  var dataOffset = proxy ? 4 : 3;
  report = new Uint8Array([0xaa, 0x55, type, ...new Array(9).fill(0)]);

  if (proxy)
    report = new Uint8Array([0xaa, 0x55, packetType.proxyPacketMsg, type, ...new Array(7).fill(0), type]);

  if (payload) {
    report.set([...payload], dataOffset);
    report[report.length - 1] = calcChecksum(report);
  }
  return report;
}

/* How many of the units the device stores go into one of the units the form shows, so
   a field can be presented in something a person thinks in and still be sent as what the
   firmware expects. Set from form.py; 1 for everything that needs no conversion. */
function scaleOf(element) {
  return Number(element.getAttribute('data-scale')) || 1;
}

function packValue(element, key, dataType, buffer) {
  const dataOffset = 1;
  var buffer = new ArrayBuffer(8);
  var view = new DataView(buffer);

  const methods = {
    "uint32": view.setUint32,
    "uint64": view.setUint32, /* Yes, I know. :-| */
    "int32": view.setInt32,
    "uint16": view.setUint16,
    "uint8": view.setUint8,
    "int16": view.setInt16,
    "int8": view.setInt8
  };

  if (dataType in methods) {
    const method = methods[dataType];
    if (element.type === 'checkbox')
      view.setUint8(dataOffset, element.checked ? 1 : 0, true);
    else
      method.call(view, dataOffset, element.value * scaleOf(element), true);
  }

  view.setUint8(0, key);
  return new Uint8Array(buffer);
}

window.addEventListener('load', function () {
  if (!("hid" in navigator)) {
    document.getElementById('warning').style.display = 'block';
  }

  this.document.getElementById('menu-buttons').addEventListener('click', function (event) {
    window[event.target.dataset.handler]();
  })
});

document.getElementById('submitButton').addEventListener('click', async () => { await saveHandler(); });

async function connectHandler() {
  if (device && device.opened)
    return;

  var devices = await navigator.hid.requestDevice({
    filters: [{ vendorId: 0x2e8a, productId: 0x107c, usagePage: 0xff00, usage: 0x10 }]
  });

  device = devices[0];
  device.open().then(async () => {
    device.addEventListener('inputreport', handleInputReport);
    document.querySelectorAll('.online').forEach(element => { element.style.opacity = 1.0; });
    await readHandler();
  });
}

async function blinkHandler() {
  await sendReport(packetType.flashLedMsg, []);
}

async function blinkBothHandler() {
  await sendReport(packetType.flashLedMsg, [], true);
}

function getValue(element) {
  if (element.type === 'checkbox')
    return element.checked ? 1 : 0;
  else
    return element.value;
}

function setValue(element, value) {
  element.setAttribute('fetched-value', value);

  if (element.type === 'checkbox')
    element.checked = value;
  else
    element.value = value;
    element.dispatchEvent(new Event('input', { bubbles: true }));
}


function updateElement(key, event) {
  var dataOffset = 4;
  var element = document.querySelector(`[data-key="${key}"]`);

  if (!element)
    return;

  const methods = {
    "uint32": event.data.getUint32,
    "uint64": event.data.getUint32, /* Yes, I know. :-| */
    "int32": event.data.getInt32,
    "uint16": event.data.getUint16,
    "uint8": event.data.getUint8,
    "int16": event.data.getInt16,
    "int8": event.data.getInt8
  };

  dataType = element.getAttribute('data-type');

  if (dataType in methods) {
    var value = methods[dataType].call(event.data, dataOffset, true) / scaleOf(element);
    setValue(element, value);

    if (element.hasAttribute('data-hex'))
      setValue(element, parseInt(value).toString(16));

    if (element.hasAttribute('data-fw-ver')) {
      /* u16 version = major * 1000 + minor + 100; */
      const major = Math.floor((value - 100) / 1000);
      const minor = (value - 100) % 1000;
      setValue(element, `v${major}.${minor}`);
    }
  }
}

async function readHandler() {
  if (!device || !device.opened)
    await connectHandler();

  await sendReport(packetType.getValAllMsg);
}

async function handleInputReport(event) {
  var data = new Uint8Array(event.data.buffer);
  var key = data[3];

  updateElement(key, event);
}

async function rebootHandler() {
  await sendReport(packetType.rebootMsg);
}

async function enterBootloaderHandler() {
  await sendReport(packetType.firmwareUpgradeMsg, true, true);
}

async function valueChangedHandler(element) {
  var key = element.getAttribute('data-key');
  var dataType = element.getAttribute('data-type');

  var origValue = element.getAttribute('fetched-value');
  var newValue = getValue(element);

  if (origValue != newValue) {
    uintBuffer = packValue(element, key, dataType);

    /* Send to both devices */
    await sendReport(packetType.setValMsg, uintBuffer, true);

    /* Set this as the current value */
    element.setAttribute('fetched-value', newValue);
  }
}

async function saveHandler() {
  const elements = document.querySelectorAll('.api');

  if (!device || !device.opened)
    return;

  for (const element of elements) {
    var origValue = element.getAttribute('fetched-value')

    if (element.hasAttribute('readonly'))
      continue;

    if (origValue != getValue(element))
      await valueChangedHandler(element);
  }
  await sendReport(packetType.saveConfigMsg, [], true);
}

async function wipeConfigHandler() {
  await sendReport(packetType.wipeConfigMsg, [], true);
}

/* ================= Screen layout editor ================= */

const layoutSvgNs = "http://www.w3.org/2000/svg";
let layoutDrag = null;
let layoutView = null;

function layoutField(row, field) {
  return row.querySelector(`[data-field="${field}"]`);
}

function layoutMonitors() {
  const monitors = [];
  document.querySelectorAll('#layout-section tr[data-monitor]').forEach(row => {
    const output = Number(layoutField(row, 'output').value);
    const m = {
      row: row,
      index: Number(row.dataset.monitor),
      output: output,
      x: Number(layoutField(row, 'x').value) || 0,
      y: Number(layoutField(row, 'y').value) || 0,
      w: Number(layoutField(row, 'w').value) || 0,
      h: Number(layoutField(row, 'h').value) || 0,
      main: layoutField(row, 'flags').checked,
    };
    if ((output === 0 || output === 1) && m.w > 0 && m.h > 0)
      monitors.push(m);
  });

  /* Name them A1, A2, B1... in table order */
  const count = {0: 0, 1: 0};
  monitors.forEach(m => { m.label = (m.output === 0 ? 'A' : 'B') + (++count[m.output]); });
  return monitors;
}

function layoutComputeView(monitors) {
  if (!monitors.length)
    return {x: 0, y: 0, w: 1920, h: 1080};

  const left = Math.min(...monitors.map(m => m.x)), top = Math.min(...monitors.map(m => m.y));
  const right = Math.max(...monitors.map(m => m.x + m.w)), bottom = Math.max(...monitors.map(m => m.y + m.h));
  const pad = Math.max(right - left, bottom - top) * 0.15;
  return {x: left - pad, y: top - pad, w: right - left + 2 * pad, h: bottom - top + 2 * pad};
}

function layoutRender() {
  const svg = document.getElementById('layout-canvas');
  if (!svg)
    return;

  const monitors = layoutMonitors();

  /* Keep the view still while dragging, otherwise it chases the mouse */
  if (!layoutDrag)
    layoutView = layoutComputeView(monitors);

  svg.setAttribute('viewBox', `${layoutView.x} ${layoutView.y} ${layoutView.w} ${layoutView.h}`);
  svg.setAttribute('preserveAspectRatio', 'xMidYMid meet');
  svg.replaceChildren();

  const fontSize = Math.max(layoutView.w, layoutView.h) / 28;

  for (const m of monitors) {
    const rect = document.createElementNS(layoutSvgNs, 'rect');
    rect.setAttribute('x', m.x);
    rect.setAttribute('y', m.y);
    rect.setAttribute('width', m.w);
    rect.setAttribute('height', m.h);
    rect.setAttribute('class', `monitor ${m.output === 0 ? 'A' : 'B'}` + (layoutDrag && layoutDrag.index === m.index ? ' dragging' : ''));
    rect.dataset.index = m.index;
    svg.appendChild(rect);

    const text = document.createElementNS(layoutSvgNs, 'text');
    text.setAttribute('x', m.x + m.w / 2);
    text.setAttribute('y', m.y + m.h / 2);
    text.setAttribute('text-anchor', 'middle');
    text.setAttribute('dominant-baseline', 'middle');
    text.setAttribute('font-size', fontSize);
    text.textContent = `${m.label}${m.main ? ' (main)' : ''}`;
    svg.appendChild(text);

    const size = document.createElementNS(layoutSvgNs, 'text');
    size.setAttribute('x', m.x + m.w / 2);
    size.setAttribute('y', m.y + m.h / 2 + fontSize * 1.2);
    size.setAttribute('text-anchor', 'middle');
    size.setAttribute('dominant-baseline', 'middle');
    size.setAttribute('font-size', fontSize * 0.6);
    size.textContent = `${m.w}x${m.h}`;
    svg.appendChild(size);
  }

  /* Live status: where DeskHop's pointer is, and which display each computer's cursor is on */
  const status = layoutStatus();
  if (status.active) {
    const osMonitors = [status.osA, status.osB];
    for (const m of monitors) {
      if (osMonitors[m.output] === m.index) {
        const outline = document.createElementNS(layoutSvgNs, 'rect');
        const inset = Math.min(m.w, m.h) * 0.04;
        outline.setAttribute('x', m.x + inset);
        outline.setAttribute('y', m.y + inset);
        outline.setAttribute('width', m.w - 2 * inset);
        outline.setAttribute('height', m.h - 2 * inset);
        outline.setAttribute('class', 'os-cursor');
        svg.appendChild(outline);
      }
      if (m.index === status.monitor)
        svg.querySelector(`rect.monitor[data-index="${m.index}"]`).classList.add('current');
    }
    const dot = document.createElementNS(layoutSvgNs, 'circle');
    dot.setAttribute('cx', status.x);
    dot.setAttribute('cy', status.y);
    dot.setAttribute('r', Math.max(layoutView.w, layoutView.h) / 90);
    dot.setAttribute('class', 'pointer');
    svg.appendChild(dot);
  }
  layoutStatusText(monitors, status);

  /* Table row labels follow the same naming */
  document.querySelectorAll('#layout-section tr[data-monitor]').forEach(row => {
    const m = monitors.find(m => m.index === Number(row.dataset.monitor));
    row.querySelector('.layout-name').textContent = m ? m.label : '-';
  });
}

function layoutPoint(svg, event) {
  const point = svg.createSVGPoint();
  point.x = event.clientX;
  point.y = event.clientY;
  return point.matrixTransform(svg.getScreenCTM().inverse());
}

/* Snap a moving edge pair (start, start+size) to the edges of the other monitors */
function layoutSnap(start, size, edges, tolerance) {
  let best = start, bestDistance = tolerance;

  for (const edge of edges) {
    for (const candidate of [edge, edge - size]) {
      const distance = Math.abs(candidate - start);
      if (distance < bestDistance) {
        best = candidate;
        bestDistance = distance;
      }
    }
  }
  return best;
}

function layoutPointerDown(event) {
  const target = event.target;
  if (!target.classList || !target.classList.contains('monitor'))
    return;

  const svg = document.getElementById('layout-canvas');
  const index = Number(target.dataset.index);
  const m = layoutMonitors().find(m => m.index === index);
  const point = layoutPoint(svg, event);

  layoutDrag = {index: index, dx: point.x - m.x, dy: point.y - m.y};
  svg.setPointerCapture(event.pointerId);
  event.preventDefault();
  layoutRender();
}

function layoutPointerMove(event) {
  if (!layoutDrag)
    return;

  const svg = document.getElementById('layout-canvas');
  const monitors = layoutMonitors();
  const m = monitors.find(m => m.index === layoutDrag.index);
  const others = monitors.filter(o => o.index !== m.index);
  const point = layoutPoint(svg, event);
  const tolerance = Math.max(layoutView.w, layoutView.h) / 40;

  let x = point.x - layoutDrag.dx;
  let y = point.y - layoutDrag.dy;

  x = layoutSnap(x, m.w, others.flatMap(o => [o.x, o.x + o.w]), tolerance);
  y = layoutSnap(y, m.h, others.flatMap(o => [o.y, o.y + o.h]), tolerance);

  layoutField(m.row, 'x').value = Math.round(x);
  layoutField(m.row, 'y').value = Math.round(y);
  layoutRender();
}

async function layoutPointerUp(event) {
  if (!layoutDrag)
    return;

  const row = document.querySelector(`#layout-section tr[data-monitor="${layoutDrag.index}"]`);
  layoutDrag = null;
  layoutRender();

  /* Send the new position to both boards */
  await valueChangedHandler(layoutField(row, 'x'));
  await valueChangedHandler(layoutField(row, 'y'));
}

function layoutStatusValue(key) {
  const element = document.querySelector(`[data-key="${key}"]`);
  return element && element.value !== '' ? Number(element.value) : null;
}

function layoutStatus() {
  return {
    active: layoutStatusValue(91) === 1,
    monitor: layoutStatusValue(92),
    osA: layoutStatusValue(93),
    osB: layoutStatusValue(94),
    x: layoutStatusValue(95),
    y: layoutStatusValue(96),
  };
}

/* Same rule as the firmware: edges this close (pixels) count as touching */
const layoutMaxGap = 64;

function layoutTouching(a, b) {
  const overlapX = Math.min(a.x + a.w, b.x + b.w) - Math.max(a.x, b.x);
  const overlapY = Math.min(a.y + a.h, b.y + b.h) - Math.max(a.y, b.y);
  const sideBySide = overlapY > 0 && (Math.abs(b.x - (a.x + a.w)) <= layoutMaxGap || Math.abs(a.x - (b.x + b.w)) <= layoutMaxGap);
  const stacked = overlapX > 0 && (Math.abs(b.y - (a.y + a.h)) <= layoutMaxGap || Math.abs(a.y - (b.y + b.h)) <= layoutMaxGap);
  return sideBySide || stacked;
}

let layoutConnectedAt = null;

/* Plain-language check of everything that stops the custom layout from working */
function layoutProblems(monitors, status) {
  const problems = [];
  const connected = typeof device !== 'undefined' && device && device.opened;
  const enabled = document.querySelector('[data-key="90"]').checked;
  const gaming = document.querySelector('[data-key="83"]');

  if (!connected)
    problems.push('Not connected to DeskHop. Click <b>Connect</b> in the menu on the left (and pick DeskHop in the window that pops up).');

  if (!enabled)
    problems.push('The custom layout is switched off. Tick <b>Use custom screen layout</b> above.');

  for (const [output, name] of [[0, 'A'], [1, 'B']]) {
    if (!monitors.some(m => m.output === output))
      problems.push(`Computer ${name} has no monitors. Add at least one row with Computer set to <b>${name}</b> and its width and height. ` +
                    'Both computers need their monitors entered, or DeskHop keeps using the classic mode.');
  }

  document.querySelectorAll('#layout-section tr[data-monitor]').forEach(row => {
    const output = Number(layoutField(row, 'output').value);
    const w = Number(layoutField(row, 'w').value), h = Number(layoutField(row, 'h').value);
    if ((output === 0 || output === 1) && (!(w > 0) || !(h > 0)))
      problems.push(`Row ${Number(row.dataset.monitor) + 1} is set to computer ${output === 0 ? 'A' : 'B'} but has no width or height, so it is ignored.`);
  });

  for (const m of monitors) {
    if (monitors.length > 1 && !monitors.some(o => o !== m && layoutTouching(m, o)))
      problems.push(`${m.label} doesn't touch any other monitor, so the pointer can never get onto it. Drag it until it sits right against another one.`);
  }

  for (let i = 0; i < monitors.length; i++)
    for (let j = i + 1; j < monitors.length; j++) {
      const a = monitors[i], b = monitors[j];
      const overlapX = Math.min(a.x + a.w, b.x + b.w) - Math.max(a.x, b.x);
      const overlapY = Math.min(a.y + a.h, b.y + b.h) - Math.max(a.y, b.y);
      if (overlapX > layoutMaxGap && overlapY > layoutMaxGap)
        problems.push(`${a.label} and ${b.label} overlap. Monitors should only touch at their edges.`);
    }

  /* Both boards must run the same firmware; the layout runs on the board with the mouse */
  const ownVersion = document.querySelector('[data-key="78"]'), otherVersion = document.querySelector('[data-key="99"]');
  if (ownVersion && otherVersion && ownVersion.value && otherVersion.value && !otherVersion.value.startsWith('v-') && ownVersion.value !== otherVersion.value)
    problems.push(`The two DeskHop boards run different firmware: this one ${ownVersion.value}, the other one ${otherVersion.value}. ` +
                  'The layout runs on the board the mouse is plugged into, so flash the same firmware onto <b>each board separately</b> ' +
                  '(hold the Pico button while plugging it into its computer, then copy the .uf2 onto the RPI-RP2 drive).');

  if (gaming && gaming.checked)
    problems.push('<b>Gaming Mode Default ON</b> is ticked under Common Config. Gaming mode turns the custom layout off.');

  if (connected && !problems.length) {
    if (layoutStatusValue(91) === null) {
      if (layoutConnectedAt && Date.now() - layoutConnectedAt > 3000)
        problems.push('DeskHop is not answering the live status requests. Click <b>Read</b>; if this stays, tell Claude.');
    } else if (!status.active) {
      problems.push('Everything here looks right, but DeskHop has not used the custom layout yet. <b>Move the mouse</b> a little. ' +
                    'If this message stays while the mouse moves, click <b>Save</b>, then <b>Exit</b>, wait for both computers to see DeskHop again, and re-open this page.');
    }
  }

  return problems;
}

function layoutStatusText(monitors, status) {
  const check = document.getElementById('layout-check');
  const box = document.getElementById('layout-status');
  if (!check || !box)
    return;

  const problems = layoutProblems(monitors, status);

  if (problems.length) {
    check.className = 'layout-check problem';
    check.innerHTML = '<b>Not working yet:</b><ul>' + problems.map(p => `<li>${p}</li>`).join('') + '</ul>';
  } else {
    check.className = 'layout-check ok';
    check.innerHTML = '<b>Custom layout is active.</b> Move the mouse: the red dot follows the pointer. ' +
                      'If the dot crosses onto a monitor but the cursor on that Mac does not, tick <b>Relative</b> for that monitor and click <b>Save</b>.';
  }

  const name = index => { const m = monitors.find(m => m.index === index); return m ? m.label : 'unknown'; };
  box.textContent = status.active
    ? `DeskHop's pointer: ${name(status.monitor)} at ${status.x}, ${status.y}.  ` +
      `Computer A's cursor was moved onto: ${name(status.osA)}.  Computer B's: ${name(status.osB)}.`
    : '';
}

/* The Relative ticks are stored together as one bit mask */
function layoutSyncRelative() {
  const mask = layoutStatusValue(97) || 0;
  document.querySelectorAll('#layout-section tr[data-monitor]').forEach(row => {
    layoutField(row, 'relative').checked = (mask >> Number(row.dataset.monitor)) & 1;
  });
}

async function layoutRelativeChanged() {
  let mask = 0;
  document.querySelectorAll('#layout-section tr[data-monitor]').forEach(row => {
    if (layoutField(row, 'relative').checked)
      mask |= 1 << Number(row.dataset.monitor);
  });
  const element = document.getElementById('layout-relative-mask');
  element.value = mask;
  await valueChangedHandler(element);
}

/* Refresh the live status a few times a second while connected */
let layoutPolling = false;
async function layoutPoll() {
  if (layoutPolling || !device || !device.opened || layoutDrag)
    return;

  layoutPolling = true;
  try {
    for (const key of [91, 92, 93, 94, 95, 96])
      await sendReport(packetType.getValMsg, [key]);
  } catch (e) {
  } finally {
    layoutPolling = false;
  }
}
setInterval(layoutPoll, 300);
setInterval(() => {
  if (typeof device !== 'undefined' && device && device.opened && !layoutConnectedAt)
    layoutConnectedAt = Date.now();
  if (!layoutDrag)
    layoutRender();
}, 1000);

/* Portrait <-> landscape */
async function layoutRotate(index) {
  const row = document.querySelector(`#layout-section tr[data-monitor="${index}"]`);
  const w = layoutField(row, 'w'), h = layoutField(row, 'h');
  [w.value, h.value] = [h.value, w.value];
  layoutRender();
  await valueChangedHandler(w);
  await valueChangedHandler(h);
}

window.addEventListener('load', function () {
  const section = document.getElementById('layout-section');
  const svg = document.getElementById('layout-canvas');
  if (!section || !svg)
    return;

  section.addEventListener('input', event => {
    if (event.target.id === 'layout-relative-mask')
      layoutSyncRelative();
    layoutRender();
  });
  section.addEventListener('change', layoutRender);
  svg.addEventListener('pointerdown', layoutPointerDown);
  svg.addEventListener('pointermove', layoutPointerMove);
  svg.addEventListener('pointerup', layoutPointerUp);
  svg.addEventListener('pointercancel', layoutPointerUp);
  layoutRender();
});
