/******
**.  TINYPenPlotter V2
*/
#pragma once

#include <Arduino.h>

static const char WEB_JS[] PROGMEM = R"JS(
let cancelJob = false;
let jobRunning = false
let IDLE_WAIT_MS = 128
let consolePaused = false;
let pausedConsoleLines = [];
const MAX_PAUSED_LOG_LINES = 2000;
let restartCheckpoint = null;
let restartInProgress = false;
let svgBedSize = null;
let currentFrameCommands = [];//when generate gcode, this stores the max x and max y
let elapsedTimerActive = false;
let elapsedTimerPaused = false;
let elapsedLastTick = 0;
let generatedSvgText = '';

function clearGeneratedSvg() {
  generatedSvgText = '';
  document.getElementById('saveSvgButton').disabled = true;
}

function saveGeneratedSvg() {
  if (!generatedSvgText) return;

  const blob = new Blob([generatedSvgText], {
    type: 'image/svg+xml;charset=utf-8'
  });
  const url = URL.createObjectURL(blob);
  const link = document.createElement('a');

  link.href = url;
  link.download = 'plotter-generated.svg';
  document.body.appendChild(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

function showTab(id) {
  document.querySelectorAll('.tab').forEach(e => e.classList.remove('active'));
  document.getElementById(id).classList.add('active');
}

function startElapsedTimer() {
  elapsedtimeMS = 0;
  elapsedLastTick = performance.now();
  elapsedTimerPaused = false;
  elapsedTimerActive = true;
}

function updateElapsedTimer(paused) {
  if (!elapsedTimerActive) return;

  const now = performance.now();

  // Count the interval since the previous update only if it was running.
  if (!elapsedTimerPaused) {
    elapsedtimeMS += now - elapsedLastTick;
  }

  elapsedLastTick = now;
  elapsedTimerPaused = paused;
}

function stopElapsedTimer() {
  if (!elapsedTimerActive) return;

  // Account for the final running interval, if any.
  updateElapsedTimer(true);
  elapsedTimerActive = false;
}

// function formatElapsedTime() {
//   return (elapsedtimeMS / 1000).toFixed(1);
// }

function formatElapsedTime() {
  const totalSeconds = elapsedtimeMS / 1000;

  if (totalSeconds < 60) {
    return `${totalSeconds.toFixed(1)} sec`;
  }

  const minutes = Math.floor(totalSeconds / 60);
  const seconds = (totalSeconds % 60).toFixed(1);

  return `${minutes} min ${seconds} sec`;
}
function log(message) {
  if (consolePaused) {
    pausedConsoleLines.push(message);

    // Bound memory if the console stays paused during a long job.
    if (pausedConsoleLines.length > MAX_PAUSED_LOG_LINES) {
      pausedConsoleLines.shift();
    }
    return;
  }

  const box = document.getElementById('console');
  box.textContent += (box.textContent ? '\n' : '') + message;
  box.scrollTop = box.scrollHeight;
}
async function setEndstopPolarity() {
  const xBox = document.getElementById('xEndstopActiveLow');
  const yBox = document.getElementById('yEndstopActiveLow');
  const oldX = !xBox.checked;
  const oldY = !yBox.checked;

  try {
    const response = await fetch('/api/endstop-polarity', {
      method: 'POST',
      headers: {'Content-Type': 'application/x-www-form-urlencoded'},
      body: 'x=' + (xBox.checked ? '1' : '0') +
            '&y=' + (yBox.checked ? '1' : '0')
    });

    const result = await response.json();
    if (!response.ok) throw new Error(result.error || 'Request failed');

    xBox.checked = result.x;
    yBox.checked = result.y;
    log('Endstop polarity saved');
  } catch (error) {
    xBox.checked = oldX;
    yBox.checked = oldY;
    log('Could not save endstop polarity: ' + error.message);
  }
}

async function control(url) {
  try {
    const response = await fetch(url);
    log(await response.text());
  } catch (error) {
    log('Request failed: ' + error);
  }
}

async function stopJob() {
  cancelJob = true;
  jobRunning = false;
  updateLineNumbers(0);

  const button = document.getElementById('restartJobButton');
  button.disabled = true;
  restartCheckpoint = null;

  try {
    const response = await fetch('/api/stop');
    const checkpoint = await response.json();

    if (!response.ok) throw new Error('Stop request failed');
    setRestartCheckpoint(checkpoint);
    log('Stopped at completed line ' + checkpoint.completedLine);
  } catch (error) {
    log('Stop request failed: ' + error);
  }
}

function setRestartCheckpoint(checkpoint) {
  restartCheckpoint =
    checkpoint && checkpoint.valid &&
    Number.isInteger(Number(checkpoint.completedLine))
      ? checkpoint
      : null;

  document.getElementById('restartJobButton').disabled =
    !restartCheckpoint;
}

function updateLineNumbers(activeLine = 0) {

  const program = document.getElementById('program');
  const gutter = document.getElementById('lineNumbers');
  const count = program.value.split(/\r?\n/).length;

  let html = '';
  for (let i = 1; i <= count; i++) {
    html += '<span class="' + (i === activeLine ? 'active' : '') +
            '">' + i + '</span>\n';
  }
  gutter.innerHTML = html;

  if (activeLine > 0) {
    const style = getComputedStyle(program);
    const lineHeight = parseFloat(style.lineHeight) || 18;
    const paddingTop = parseFloat(style.paddingTop) || 0;
    const lineTop = paddingTop + (activeLine - 1) * lineHeight;
    const lineBottom = lineTop + lineHeight;
    const viewTop = program.scrollTop;
    const viewBottom = viewTop + program.clientHeight;

    if (lineTop < viewTop || lineBottom > viewBottom) {
      program.scrollTop = Math.max(0, lineTop - 2 * lineHeight);
    }
  }

  gutter.scrollTop = program.scrollTop;
}

document.getElementById('program').addEventListener('input', () => {
  updateLineNumbers();
});

document.getElementById('program').addEventListener('scroll', event => {
  document.getElementById('lineNumbers').scrollTop = event.target.scrollTop;
});


async function loadFile(input) {
 
  if (input.files && input.files[0]) {
    document.getElementById('program').value =
      await input.files[0].text();
    updateLineNumbers();
  }
}

function saveFile() {
  const contents = document.getElementById('program').value;
  const filename = prompt('Save G-code as:', 'plotter.gcode');

  if (filename === null) return;

  let name = filename.trim();
  if (!name) name = 'plotter.gcode';
  if (!/\.[a-z0-9]+$/i.test(name)) name += '.gcode';

  const blob = new Blob([contents], {type: 'text/plain'});
  const link = document.createElement('a');
  link.href = URL.createObjectURL(blob);
  link.download = name;
  link.click();
  URL.revokeObjectURL(link.href);
}

async function command(gcode) {
  if (!gcode.trim()) return;

  try {
    const response = await fetch(
      '/api/cmd?g=' + encodeURIComponent(gcode)
    );
    log(await response.text());
  } catch (error) {
    log('Command failed: ' + error);
  }
}

async function jog(x, y) {
  const distance = Number(document.getElementById('dist').value);
  const response = await fetch('/api/jog?x=' + (x * distance) +
                               '&y=' + (y * distance));
  log(await response.text());
}
async function getStatus(manual = false) {
  
  try {
    if (!jobRunning && !manual) return;

    const response = await fetch('/api/status');
    const status = await response.json();

    updateElapsedTimer(Boolean(status.paused));


    const countText =
    document.getElementById('gcodeLineCount')?.textContent || '';
    const totalLines = countText.match(/\d[\d,]*/)?.[0] || '?';

    document.getElementById('progress').textContent =
  status.state + ' | owner: ' + status.owner +
  ' | line: ' + status.line + ' of ' + totalLines +
  ' | X: ' + status.x + ' Y: ' + status.y +
  ' | elapsed: ' + formatElapsedTime() ;


   if (status.debug) {
      status.debug.split('\n').filter(Boolean).forEach(line => log(line));
    }
    updateLineNumbers(Number(status.line));
    return status;
  } catch (error) {
    log('Status error: ' + error);
    return null;
  }
}

const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));


async function loadSvgBedSize() {
  const response = await fetch('/api/bed-size');
  if (!response.ok) throw new Error('Could not load bed size');
  svgBedSize = await response.json();

  document.getElementById('svgWidth').max = svgBedSize.x;
  document.getElementById('svgHeight').max = svgBedSize.y;
  document.getElementById('svgBedLimit').textContent =
    `Maximum: ${svgBedSize.x} mm X ${svgBedSize.y} mm`;
}

function readSvgDimension(id, max, label) {
  const input = document.getElementById(id);
  const value = Number(input.value);

  if (!Number.isFinite(value) || value < 1 || value > max) {
    input.setCustomValidity(`${label} must be from 1 to ${max} mm.`);
    input.reportValidity();
    return null;
  }

  input.setCustomValidity('');
  return value;
}

async function waitUntilIdle() {
  while (!cancelJob) {
    const status = await getStatus();

    if (cancelJob) return false;

    if (status) {
      log(`Waiting: busy=${status.busy}, paused=${status.paused}, ` +
          `state=${status.state}, line=${status.line}`);

      if (!status.busy && !status.paused) return true;
    }

    await sleep(IDLE_WAIT_MS);
  }
  return false;
}

function toggleConsolePause() {
  const button = document.getElementById('pauseConsoleButton');

  if (!consolePaused) {
    consolePaused = true;
    button.textContent = 'Resume console';
    return;
  }

  consolePaused = false;
  button.textContent = 'Pause console';

  if (pausedConsoleLines.length) {
    const box = document.getElementById('console');
    const buffered = pausedConsoleLines.join('\n');
    box.textContent += (box.textContent ? '\n' : '') + buffered;
    box.scrollTop = box.scrollHeight;
    pausedConsoleLines = [];
  }
}

async function queueJobLine(lineNumber, gcode) {
  let fullMessageLogged = false;

  while (!cancelJob) {
    const response = await fetch(
      '/api/line?n=' + lineNumber +
      '&g=' + encodeURIComponent(gcode)
    );

    if (cancelJob) return false;

    if (response.ok) {
      // A successful enqueue ends the current queue-full episode.
      fullMessageLogged = false;
      return true;
    }

    if (response.status === 429) {
      if (!fullMessageLogged) {
        log('Queue full; waiting to enqueue line ' + lineNumber);
        fullMessageLogged = true;
      }

      await sleep(IDLE_WAIT_MS);
      continue;
    }

    throw new Error(await response.text());
  }

  return false;
}

async function runJob(startLine = 1) {
  if (jobRunning) {
    log('A job is already running');
    return;
  }

  startElapsedTimer();
  cancelJob = false;

  cancelJob = false;

  const lines = document.getElementById('program').value.split(/\r?\n/);

  try {
    const startResponse = await fetch('/api/start');
    if (!startResponse.ok) {
      throw new Error(await startResponse.text());
    }

    jobRunning = true;
    log('Web G-code job started');

    let endCommandQueued = false;

    for (let i = startLine - 1; i < lines.length; i++) {
      if (cancelJob) break;

      const line = lines[i].trim();
      if (!line || line.startsWith(';')) continue;

      const accepted = await queueJobLine(i + 1, lines[i]);
      if (!accepted) break;

      log('Queued line ' + (i + 1) + ': ' + line);

      // M2/M30 ends the job. Don't send later lines. 
      if (/^M(2|30)\b/i.test(line)) {
        endCommandQueued = true;
        break;
      }
    }

    if (cancelJob) {
      log('Job stopped');
      return;
    }

    if (!endCommandQueued) {
      const endLine = lines.length + 1;
      const accepted = await queueJobLine(endLine, 'M30');
      if (!accepted) {
        log('Job stopped');
        return;
      }
      log('Queued appended M30');
    }

    // Only wait for idle after the whole job has been queued.
    while (!cancelJob) {
      const status = await getStatus(true);
      if (status && !status.busy && !status.paused) {
        log('Job complete');
        return;
      }
      await sleep(250);
    }

    log('Job stopped');
  } catch (error) {
  log('Job failed: ' + error.message);

  cancelJob = true;
  try {
    const response = await fetch('/api/stop');
    const checkpoint = await response.json();
    if (response.ok) {
      setRestartCheckpoint(checkpoint);
      if (checkpoint.valid) {
        log('Restart is available from line ' +
            (Number(checkpoint.completedLine) + 1));
      }
    }
  } catch (stopError) {
    log('Could not retrieve stop checkpoint: ' + stopError);
  }
} finally {
  stopElapsedTimer();
  jobRunning = false;
  updateLineNumbers(0);
}
}

function escapeHtml(text) {
  return text.replace(/&/g, '&amp;')
             .replace(/</g, '&lt;')
             .replace(/>/g, '&gt;')
             .replace(/"/g, '&quot;')
             .replace(/'/g, '&#39;');
}

function renderMarkdown(markdown) {
  const lines = markdown.split(/\r?\n/);
  let html = '';
  let inList = false;

  for (const rawLine of lines) {
    const line = rawLine.trim();

    if (!line) {
      if (inList) {
        html += '</ul>';
        inList = false;
      }
      continue;
    }

    const heading = line.match(/^(#{1,3})\s+(.+)$/);
    if (heading) {
      if (inList) {
        html += '</ul>';
        inList = false;
      }
      const level = heading[1].length;
      html += '<h' + level + '>' +
              escapeHtml(heading[2]) +
              '</h' + level + '>';
      continue;
    }

    if (line.startsWith('- ')) {
      if (!inList) {
        html += '<ul>';
        inList = true;
      }
      html += '<li>' +
              escapeHtml(line.slice(2)).replace(
                /`([^`]+)`/g, '<code>$1</code>') +
              '</li>';
      continue;
    }

    if (inList) {
      html += '</ul>';
      inList = false;
    }

    html += '<p>' +
            escapeHtml(line).replace(
              /`([^`]+)`/g, '<code>$1</code>') +
            '</p>';
  }

  if (inList) html += '</ul>';
  return html;
}

async function refreshHelp() {
  const response = await fetch('/api/help');
  document.getElementById('helpText').innerHTML =
    renderMarkdown(await response.text());
}

async function setDebugLogging(enabled) {
  const checkbox = document.getElementById('debugLogging');

  try {
    const response = await fetch('/api/debug-logging', {
      method: 'POST',
      headers: {'Content-Type': 'application/x-www-form-urlencoded'},
      body: 'enabled=' + (enabled ? '1' : '0')
    });

    const result = await response.json();
    if (!response.ok) throw new Error(result.error || 'Request failed');

    checkbox.checked = result.enabled;
    log('Debug logging ' + (result.enabled ? 'enabled' : 'disabled'));
  } catch (error) {
    checkbox.checked = !enabled;
    log('Could not change debug logging: ' + error);
  }
}
async function updateSvgInfo(file) {
  const status = document.getElementById('svgInfoStatus');

  if (!file) {
    status.textContent = 'Choose an SVG to see its size and complexity.';
    for (const id of [
      'svgFileSize',
      'svgShapeCount',
      'svgPoints',
      'svgPathDataChars',
      'svgRemoved'
    ]) {
      document.getElementById(id).textContent = '—';
    }
    return;
  }

  try {
    const text = await file.text();
    const doc = new DOMParser().parseFromString(text, 'image/svg+xml');

    if (doc.querySelector('parsererror')) {
      status.textContent = 'Invalid SVG.';
      document.getElementById('svgFileSize').textContent =
        `${(file.size / 1024).toFixed(1)} KB`;
      return;
    }

    const shapeCount = doc.querySelectorAll(
      'path,line,polyline,polygon,rect,circle,ellipse'
    ).length;

    const pathDataChars = [...doc.querySelectorAll('path')]
      .reduce((total, path) =>
        total + (path.getAttribute('d') || '').length, 0);

    document.getElementById('svgFileSize').textContent =
      `${(file.size / 1024).toFixed(1)} KB`;
    document.getElementById('svgShapeCount').textContent =
      shapeCount.toLocaleString();
    document.getElementById('svgPoints').textContent = '-';
    document.getElementById('svgPathDataChars').textContent =
      pathDataChars.toLocaleString();
    document.getElementById('svgRemoved').textContent = '-';
    status.textContent = '';
  } catch (error) {
    status.textContent = `Could not read SVG: ${error.message}`;
  }
}
const DRAWING_FEED_KEY = 'drawingFeedRate';

async function getFrameFeedRate() {
  const response = await fetch('/api/motion-limits');
  if (!response.ok) throw new Error('Could not load motion feed limits');

  const limits = await response.json();
  const maxFeed = Number(limits.maxFeed);
  const defaultFeed = Number(limits.defaultFeed);

  const saved = localStorage.getItem(DRAWING_FEED_KEY);
  const savedFeed = saved === null ? NaN : Number(saved);

  const preferredFeed = Number.isFinite(savedFeed) && savedFeed > 0
    ? savedFeed
    : defaultFeed;
  
  return Math.min(preferredFeed, maxFeed);
}

async function makeFrameCommands(maxX, maxY) {
  const feedRate = await getFrameFeedRate();

  return [
    'G28 X0 Y0',
    'M5',
    `G1 X${maxX.toFixed(3)} Y0 F${feedRate}`,
    `G1 X${maxX.toFixed(3)} Y${maxY.toFixed(3)} F${feedRate}`,
    `G1 X0 Y${maxY.toFixed(3)} F${feedRate}`,
    `G1 X0 Y0 F${feedRate}`,
  ];
}


function previewSvg(input) {
  clearGeneratedSvg()

  const hasFile = Boolean(input.files && input.files.length);
  document.getElementById('svg-upload-step').hidden = !hasFile;
  document.getElementById('svgPreviewPanel').hidden = !hasFile;
  if (!hasFile) return;
  
  document.getElementById('svgFileName').textContent =
  input.files?.[0]?.name || 'No file selected';
  const preview = document.getElementById('svgPreview');
  const message = document.getElementById('svgMessage');
  const generateButton = document.getElementById('generateSvgButton');
  const simplifyButton = document.getElementById('simplifySVGButton');


  updateSvgInfo(input.files[0])

  if (preview.dataset.url) {
    URL.revokeObjectURL(preview.dataset.url);
    delete preview.dataset.url;
  }

  const file = input.files && input.files[0];

  if (!file) {
    preview.removeAttribute('src');
    preview.style.display = 'none';
    generateButton.disabled = true;
    simplifyButton.disabled = true;
    message.textContent = '';
    return;
  }

  preview.dataset.url = URL.createObjectURL(file);
  preview.src = preview.dataset.url;
  preview.style.display = 'block';
  generateButton.disabled = false;
  simplifyButton.disabled = false;
  message.textContent = 'SVG loaded. Ready to generate G-code.';
}

async function restartJob() {
  if (!restartCheckpoint || jobRunning) return;

  const checkpoint = restartCheckpoint;
  const startLine = Number(checkpoint.completedLine) + 1;
  const lines = document.getElementById('program').value.split(/\r?\n/);

  if (startLine > lines.length) {
    log('There are no remaining G-code lines to run.');
    return;
  }

  restartInProgress = true;
  document.getElementById('restartJobButton').disabled = true;

  try {
    await runControlCommand('M5'); // pen up
    await runControlCommand('G28'); // home
    await runControlCommand(
      `G0 X${Number(checkpoint.x).toFixed(3)} Y${Number(checkpoint.y).toFixed(3)}`
    );

    if (checkpoint.penUp === false) {
      await runControlCommand('M3'); // restore pen-down state
    }

    restartCheckpoint = null;
    await runJob(startLine);
  } catch (error) {
    log('Restart failed: ' + error.message);
    document.getElementById('restartJobButton').disabled = false;
  } finally {
    restartInProgress = false;
  }
}

async function frame() {
  if (!currentFrameCommands.length) {
    log('Generate G-code before framing.');
    return;
  }
  if (jobRunning) {
    log('Cannot frame while a G-code job is running.');
    return;
  }

  try {
    log('Frame started');
    for (const command of currentFrameCommands) {
      await runControlCommand(command);
    }
    log('Frame complete');
  } catch (error) {
    log('Frame failed: ' + error.message);
  }
}

async function runControlCommand(gcode) {
  log('Sending: ' + gcode);
  const response = await fetch(
    '/api/cmd?g=' + encodeURIComponent(gcode)
  );
  const message = await response.text();
  log(`Response (${response.status}): ${message}`);

  if (!response.ok) throw new Error(message);

  for (let i = 0; i < 240; i++) {
    const statusResponse = await fetch('/api/status');
    if (statusResponse.ok) {
      const status = await statusResponse.json();
      if (status.debug) {
        log(status.debug);
      }
      if (!status.busy) return;
    }
    await sleep(250);
  }
  throw new Error('Timed out waiting for ' + gcode);
}
  
async function setOwnershipLock(enabled) {
  const checkbox = document.getElementById('ownershipLock');
  try {
    const response = await fetch('/api/ownership-lock', {
      method: 'POST',
      headers: {'Content-Type': 'application/x-www-form-urlencoded'},
      body: 'enabled=' + (enabled ? '1' : '0')
    });

    const result = await response.json();
    if (!response.ok) throw new Error(result.error || 'Request failed');

    checkbox.checked = result.enabled;
    log('USB/web ownership lock ' +
        (result.enabled ? 'enabled' : 'disabled'));
  } catch (error) {
    checkbox.checked = !enabled;
    log('Could not change ownership lock: ' + error);
  }
}

async function refreshSettings() {
  const response = await fetch('/api/settings');
  document.getElementById('settings').innerHTML =
    await response.text(); 
}

async function sendSettingAndWait(gcode) {
  const response = await fetch(
    '/api/cmd?g=' + encodeURIComponent(gcode)
  );
  const message = await response.text();
  log(message);

  if (!response.ok) {
    throw new Error(message);
  }

  for (let i = 0; i < 120; i++) {
    const status = await getStatus();
    if (status && !status.busy) return;
    await sleep(250);
  }

  throw new Error('Timed out waiting for the setting command.');
}

async function storeSteps(axis) {
  const key = String(axis).toUpperCase();
  if (key !== 'X' && key !== 'Y') return;

  const lower = key.toLowerCase();
  const value = document.getElementById(lower + 'NewSteps').textContent.trim();
  const button = document.getElementById('save' + key + 'Steps');

  if (!(Number(value) > 0)) return;

  button.disabled = true;

  try {
    await sendSettingAndWait((key === 'X' ? '$100=' : '$101=') + value);

    document.getElementById(lower + 'CurrentSteps').textContent = value;

    const settingCell = document.getElementById(lower + 'StepsSetting');
    if (settingCell) settingCell.textContent = value;

    log(key + ' steps/mm stored.');
  } catch (error) {
    button.disabled = false;
    log('Could not store ' + key + ' steps/mm: ' + error.message);
  }
}

function calculateSteps(axis) {
  const key = String(axis ?? '').toLowerCase();
  if (key !== 'x' && key !== 'y') {
    console.error(`calculateSteps: invalid axis "${axis}"`);
    return;
  }

  const getElement = (id) => {
    const element = document.getElementById(id);
    if (!element) console.error(`calculateSteps: missing #${id}`);
    return element;
  };

  const saveButton = getElement(`save${key.toUpperCase()}Steps`);
  const currentElement = getElement(`${key}CurrentSteps`);
  const commandedElement = getElement(`${key}CommandDistance`);
  const measuredElement = getElement(`${key}MeasuredDistance`);
  const resultElement = getElement(`${key}NewSteps`);

  // If required page elements are missing, stop safely.
  if (!saveButton || !currentElement || !commandedElement ||
      !measuredElement || !resultElement) {
    return;
  }

  saveButton.disabled = true;

  const current = Number(currentElement.textContent.trim());
  const commanded = Number(commandedElement.value);
  const measured = Number(measuredElement.value);

  if (![current, commanded, measured].every(
    value => Number.isFinite(value) && value > 0
  )) {
    resultElement.textContent = '—';
    return;
  }

  const result = current * commanded / measured;

  if (!Number.isFinite(result)) {
    resultElement.textContent = '—';
    return;
  }

  resultElement.textContent = result.toFixed(2);
  saveButton.disabled = false;
}



async function loadDrawingFeedRate() {
  const input = document.getElementById('drawingFeedRate');
  if (!input) return;

  const response = await fetch('/api/motion-limits');
  if (!response.ok) throw new Error('Could not load motion feed limits');

  const limits = await response.json();
  const maxFeed = Number(limits.maxFeed);
  const defaultFeed = Number(limits.defaultFeed);

  if (!Number.isFinite(maxFeed) || maxFeed < 1 ||
      !Number.isFinite(defaultFeed) || defaultFeed < 1) {
    throw new Error('Invalid motion feed limits');
  }

  input.max = String(maxFeed);

  const rawSaved = localStorage.getItem(DRAWING_FEED_KEY);
  const saved = rawSaved === null ? NaN : Number(rawSaved);
  const feedRate = Number.isFinite(saved) && saved >= 1
    ? Math.min(saved, maxFeed)
    : Math.min(defaultFeed, maxFeed);

  input.value = String(feedRate);
}

function saveDrawingFeedRate() {
  const input = document.getElementById('drawingFeedRate');
  if (!input) return false;

  const value = Number(input.value);
  const maxFeed = Number(input.max);

  if (!Number.isFinite(maxFeed) || maxFeed < 1) {
    input.setCustomValidity('Feed-rate limit has not loaded yet.');
    input.reportValidity();
    return false;
  }

  if (!Number.isFinite(value) || value < 1 || value > maxFeed) {
    input.setCustomValidity(`Enter a feed from 1 to ${maxFeed} mm/min.`);
    input.reportValidity();
    return false;
  }

  input.setCustomValidity('');
  input.value = String(Math.round(value));
  localStorage.setItem(DRAWING_FEED_KEY, input.value);
  return true;
}
//double line
// async function rasterFileToSvg(file) {
//   const image = await createImageBitmap(file);

//   // Bound memory and tracing work on phones and smaller devices.
//   const maxPixels = 1_200_000;
//   const scale = Math.min(
//     1,
//     Math.sqrt(maxPixels / (image.width * image.height))
//   );
//   const width = Math.max(1, Math.round(image.width * scale));
//   const height = Math.max(1, Math.round(image.height * scale));

//   const canvas = document.createElement('canvas');
//   canvas.width = width;
//   canvas.height = height;

//   const ctx = canvas.getContext('2d', { willReadFrequently: true });
//   if (!ctx) throw new Error('Could not create image canvas.');

//   // White background handles transparent PNGs.
//   ctx.fillStyle = '#fff';
//   ctx.fillRect(0, 0, width, height);
//   ctx.drawImage(image, 0, 0, width, height);
//   image.close?.();

//   const pixels = ctx.getImageData(0, 0, width, height).data;
//   const isBlack = new Uint8Array(width * height);

//   // Lower threshold = darker pixels are required to count as black.
//   const threshold = 180;

//   for (let y = 0; y < height; y++) {
//     for (let x = 0; x < width; x++) {
//       const p = (y * width + x) * 4;
//       const luminance =
//         0.2126 * pixels[p] +
//         0.7152 * pixels[p + 1] +
//         0.0722 * pixels[p + 2];

//       if (luminance < threshold) isBlack[y * width + x] = 1;
//     }
//   }

//   // Add directed edges around black pixels only where the neighboring
//   // pixel is white or outside the image.
//   const edges = [];
//   const starts = new Map();

//   function addEdge(x1, y1, x2, y2) {
//     const edge = { x1, y1, x2, y2, used: false };
//     const key = `${x1},${y1}`;
//     if (!starts.has(key)) starts.set(key, []);
//     starts.get(key).push(edge);
//     edges.push(edge);
//   }

//   const blackAt = (x, y) =>
//     x >= 0 && x < width && y >= 0 && y < height &&
//     isBlack[y * width + x] !== 0;

//   for (let y = 0; y < height; y++) {
//     for (let x = 0; x < width; x++) {
//       if (!blackAt(x, y)) continue;

//       if (!blackAt(x, y - 1)) addEdge(x, y, x + 1, y);
//       if (!blackAt(x + 1, y)) addEdge(x + 1, y, x + 1, y + 1);
//       if (!blackAt(x, y + 1)) addEdge(x + 1, y + 1, x, y + 1);
//       if (!blackAt(x - 1, y)) addEdge(x, y + 1, x, y);
//     }
//   }

//   // Follow edges into closed contours; discard collinear intermediate
//   // points to keep path data smaller.
//   const paths = [];

//   for (const first of edges) {
//     if (first.used) continue;

//     const points = [{ x: first.x1, y: first.y1 }];
//     let edge = first;
//     let closed = false;
//     let guard = 0;

//     while (edge && !edge.used && guard++ <= edges.length) {
//       edge.used = true;
//       points.push({ x: edge.x2, y: edge.y2 });

//       if (edge.x2 === first.x1 && edge.y2 === first.y1) {
//         closed = true;
//         break;
//       }

//       const candidates = (starts.get(`${edge.x2},${edge.y2}`) || [])
//         .filter(candidate => !candidate.used);

//       edge = candidates[0] || null;
//     }

//     if (!closed || points.length < 4) continue;

//     const simplified = [];
//     for (let i = 0; i < points.length; i++) {
//       const previous = points[(i + points.length - 1) % points.length];
//       const current = points[i];
//       const next = points[(i + 1) % points.length];

//       const straight =
//         (previous.x === current.x && current.x === next.x) ||
//         (previous.y === current.y && current.y === next.y);

//       if (!straight) simplified.push(current);
//     }

//     if (simplified.length >= 3) {
//       paths.push(
//         'M' + simplified.map(p => `${p.x} ${p.y}`).join(' L') + ' Z'
//       );
//     }
//   }

//   if (!paths.length) {
//     throw new Error('No dark outlines found. Try a darker image or adjust the threshold.');
//   }

//   const svgText =
//     `<svg xmlns="http://www.w3.org/2000/svg" ` +
//     `width="${width}" height="${height}" ` +
//     `viewBox="0 0 ${width} ${height}">` +
//     `<g fill="none" stroke="#000" stroke-width="1">` +
//     paths.map(d => `<path d="${d}"/>`).join('') +
//     `</g></svg>`;

//   const baseName = file.name.replace(/\.[^.]+$/, '');
//   return new File(
//     [svgText],
//     `${baseName}-traced.svg`,
//     { type: 'image/svg+xml' }
//   );
// }

//sinbgle line center
//it uses Zhang–Suen thinning to reduce black strokes to one-pixel-wide skeletons, then writes those skeletons as SVG paths
// async function rasterFileToSvg(file) {
//   const image = await createImageBitmap(file);

//   // Thinning is computationally intensive, so limit the working image size.
//   const maxPixels = 300_000;
//   const scale = Math.min(
//     1,
//     Math.sqrt(maxPixels / (image.width * image.height))
//   );
//   const width = Math.max(1, Math.round(image.width * scale));
//   const height = Math.max(1, Math.round(image.height * scale));

//   const canvas = document.createElement('canvas');
//   canvas.width = width;
//   canvas.height = height;

//   const ctx = canvas.getContext('2d', { willReadFrequently: true });
//   if (!ctx) {
//     image.close?.();
//     throw new Error('Could not create image canvas.');
//   }

//   // Composite transparent images onto white before thresholding.
//   ctx.fillStyle = '#fff';
//   ctx.fillRect(0, 0, width, height);
//   ctx.drawImage(image, 0, 0, width, height);
//   image.close?.();

//   const pixels = ctx.getImageData(0, 0, width, height).data;
//   const mask = new Uint8Array(width * height);
//   const threshold = 180;

//   for (let i = 0; i < mask.length; i++) {
//     const p = i * 4;
//     const luminance =
//       0.2126 * pixels[p] +
//       0.7152 * pixels[p + 1] +
//       0.0722 * pixels[p + 2];

//     if (luminance < threshold) mask[i] = 1;
//   }

//   // Zhang–Suen thinning: repeatedly remove boundary pixels while
//   // preserving connectivity, until the strokes are approximately one pixel
//   // wide.
//   const at = (x, y) => mask[y * width + x];

//   function thinPass(pass) {
//     const remove = [];

//     for (let y = 1; y < height - 1; y++) {
//       for (let x = 1; x < width - 1; x++) {
//         const i = y * width + x;
//         if (!mask[i]) continue;

//         // Clockwise neighbors: N, NE, E, SE, S, SW, W, NW.
//         const p = [
//           at(x, y - 1),
//           at(x + 1, y - 1),
//           at(x + 1, y),
//           at(x + 1, y + 1),
//           at(x, y + 1),
//           at(x - 1, y + 1),
//           at(x - 1, y),
//           at(x - 1, y - 1)
//         ];

//         const count = p.reduce((sum, value) => sum + value, 0);
//         if (count < 2 || count > 6) continue;

//         let transitions = 0;
//         for (let k = 0; k < 8; k++) {
//           if (p[k] === 0 && p[(k + 1) % 8] === 1) transitions++;
//         }
//         if (transitions !== 1) continue;

//         const n = p[0], e = p[2], s = p[4], w = p[6];

//         if (pass === 0) {
//           if (n * e * s !== 0) continue;
//           if (e * s * w !== 0) continue;
//         } else {
//           if (n * e * w !== 0) continue;
//           if (n * s * w !== 0) continue;
//         }

//         remove.push(i);
//       }
//     }

//     for (const i of remove) mask[i] = 0;
//     return remove.length > 0;
//   }

//   let changed = true;
//   let iterations = 0;
//   const maxIterations = 100;

//   while (changed && iterations++ < maxIterations) {
//     changed = thinPass(0);
//     changed = thinPass(1) || changed;
//   }

//   if (changed) {
//     throw new Error(
//       'Image tracing took too long. Try a smaller or simpler image.'
//     );
//   }

//   // Build a graph from skeleton pixels. Suppress a diagonal connection when
//   // an orthogonal skeleton pixel already connects the same corner; this
//   // reduces false shortcuts at right-angle joins.
//   const neighbors = new Map();
//   const directions = [
//     [-1, -1], [0, -1], [1, -1],
//     [-1,  0],           [1,  0],
//     [-1,  1], [0,  1], [1,  1]
//   ];

//   for (let y = 0; y < height; y++) {
//     for (let x = 0; x < width; x++) {
//       const index = y * width + x;
//       if (!mask[index]) continue;

//       const list = [];

//       for (const [dx, dy] of directions) {
//         const nx = x + dx;
//         const ny = y + dy;
//         if (nx < 0 || nx >= width || ny < 0 || ny >= height) continue;

//         const next = ny * width + nx;
//         if (!mask[next]) continue;

//         if (dx !== 0 && dy !== 0) {
//           const horizontal = y * width + nx;
//           const vertical = ny * width + x;
//           if (mask[horizontal] || mask[vertical]) continue;
//         }

//         list.push(next);
//       }

//       neighbors.set(index, list);
//     }
//   }

//   if (!neighbors.size) {
//     throw new Error(
//       'No dark outlines found. Try a darker image or adjust the threshold.'
//     );
//   }

//   const visitedEdges = new Set();
//   const edgeKey = (a, b) => a < b ? `${a}:${b}` : `${b}:${a}`;

//   function tracePath(start, firstNext) {
//     const points = [start];
//     let previous = start;
//     let current = firstNext;
//     visitedEdges.add(edgeKey(previous, current));

//     let guard = 0;

//     while (guard++ <= neighbors.size + 1) {
//       points.push(current);

//       // Stop at endpoints and junctions.
//       const adjacent = neighbors.get(current) || [];
//       if (adjacent.length !== 2) break;

//       const next = adjacent[0] === previous ? adjacent[1] : adjacent[0];
//       const key = edgeKey(current, next);

//       if (visitedEdges.has(key)) break;

//       visitedEdges.add(key);
//       previous = current;
//       current = next;

//       if (current === start) {
//         points.push(current);
//         break;
//       }
//     }

//     return points;
//   }

//   const chains = [];

//   // First trace branches from endpoints and junctions.
//   for (const [index, adjacent] of neighbors) {
//     if (adjacent.length === 2) continue;

//     for (const next of adjacent) {
//       const key = edgeKey(index, next);
//       if (!visitedEdges.has(key)) {
//         chains.push(tracePath(index, next));
//       }
//     }
//   }

//   // Then trace any remaining closed loops.
//   for (const [index, adjacent] of neighbors) {
//     for (const next of adjacent) {
//       const key = edgeKey(index, next);
//       if (!visitedEdges.has(key)) {
//         chains.push(tracePath(index, next));
//       }
//     }
//   }

//   function simplifyChain(indices) {
//     const points = indices.map(index => ({
//       x: (index % width) + 0.5,
//       y: Math.floor(index / width) + 0.5
//     }));

//     if (points.length < 3) return points;

//     const result = [points[0]];

//     for (let i = 1; i < points.length - 1; i++) {
//       const a = result[result.length - 1];
//       const b = points[i];
//       const c = points[i + 1];

//       const cross =
//         (b.x - a.x) * (c.y - b.y) -
//         (b.y - a.y) * (c.x - b.x);

//       if (Math.abs(cross) > 0.001) result.push(b);
//     }

//     result.push(points[points.length - 1]);
//     return result;
//   }

//   const pathElements = [];

//   for (const chain of chains) {
//     const points = simplifyChain(chain);
//     if (points.length < 2) continue;

//     const d = points
//       .map((point, index) =>
//         `${index === 0 ? 'M' : 'L'}${point.x} ${point.y}`
//       )
//       .join(' ');

//     pathElements.push(`<path d="${d}"/>`);
//   }

//   if (!pathElements.length) {
//     throw new Error('Could not trace any image lines.');
//   }

//   const svgText =
//     `<svg xmlns="http://www.w3.org/2000/svg" ` +
//     `width="${width}" height="${height}" ` +
//     `viewBox="0 0 ${width} ${height}">` +
//     `<g fill="none" stroke="#000" stroke-width="1">` +
//     pathElements.join('') +
//     `</g></svg>`;

//   const baseName = file.name.replace(/\.[^.]+$/, '');
//   return new File(
//     [svgText],
//     `${baseName}-centerline.svg`,
//     { type: 'image/svg+xml' }
//   );
// }

//USAGE: const svgFile = await rasterFileToSvg(file, {
//   pixelCap: 600_000,
//   smoothingPasses: 2,
//   simplificationTolerance: 0.7
// });
async function rasterFileToSvg(file, options = {}) {
  const {
    pixelCap = 300_000,
    smoothingPasses = 2,
    simplificationTolerance = 0.7
  } = options;

  if (!Number.isFinite(pixelCap) || pixelCap < 1) {
    throw new Error('pixelCap must be a positive number.');
  }

  if (
    !Number.isFinite(smoothingPasses) ||
    smoothingPasses < 0 ||
    !Number.isInteger(smoothingPasses)
  ) {
    throw new Error('smoothingPasses must be a nonnegative integer.');
  }

  if (
    !Number.isFinite(simplificationTolerance) ||
    simplificationTolerance < 0
  ) {
    throw new Error('simplificationTolerance must be zero or greater.');
  }
  if (!(file instanceof Blob)) {
    throw new TypeError(
      `Expected a File or Blob; received ${file?.constructor?.name ?? typeof file}`
    );
  }
  const image = await createImageBitmap(file);

  try {
    // Downscale only when the source exceeds the requested pixel cap.
    const sourcePixels = image.width * image.height;
    const scale = Math.min(1, Math.sqrt(pixelCap / sourcePixels));
    const width = Math.max(1, Math.round(image.width * scale));
    const height = Math.max(1, Math.round(image.height * scale));

    const canvas = document.createElement('canvas');
    canvas.width = width;
    canvas.height = height;

    const ctx = canvas.getContext('2d', { willReadFrequently: true });
    if (!ctx) {
      throw new Error('Could not create image canvas.');
    }

    // Composite transparent images onto white before thresholding.
    ctx.fillStyle = '#fff';
    ctx.fillRect(0, 0, width, height);
    ctx.drawImage(image, 0, 0, width, height);

    const pixels = ctx.getImageData(0, 0, width, height).data;
    const mask = new Uint8Array(width * height);
    const threshold = 180;

    for (let i = 0; i < mask.length; i++) {
      const p = i * 4;
      const luminance =
        0.2126 * pixels[p] +
        0.7152 * pixels[p + 1] +
        0.0722 * pixels[p + 2];

      if (luminance < threshold) mask[i] = 1;
    }

    // Zhang–Suen thinning: reduce dark strokes to a one-pixel skeleton.
    const at = (x, y) => mask[y * width + x];

    function thinPass(pass) {
      const remove = [];

      for (let y = 1; y < height - 1; y++) {
        for (let x = 1; x < width - 1; x++) {
          const i = y * width + x;
          if (!mask[i]) continue;

          // Clockwise neighbors: N, NE, E, SE, S, SW, W, NW.
          const p = [
            at(x, y - 1),
            at(x + 1, y - 1),
            at(x + 1, y),
            at(x + 1, y + 1),
            at(x, y + 1),
            at(x - 1, y + 1),
            at(x - 1, y),
            at(x - 1, y - 1)
          ];

          const count = p.reduce((sum, value) => sum + value, 0);
          if (count < 2 || count > 6) continue;

          let transitions = 0;
          for (let k = 0; k < 8; k++) {
            if (p[k] === 0 && p[(k + 1) % 8] === 1) transitions++;
          }
          if (transitions !== 1) continue;

          const n = p[0];
          const e = p[2];
          const s = p[4];
          const w = p[6];

          if (pass === 0) {
            if (n * e * s !== 0) continue;
            if (e * s * w !== 0) continue;
          } else {
            if (n * e * w !== 0) continue;
            if (n * s * w !== 0) continue;
          }

          remove.push(i);
        }
      }

      for (const i of remove) mask[i] = 0;
      return remove.length > 0;
    }

    let changed = true;
    let iterations = 0;
    const maxIterations = 100;

    while (changed && iterations++ < maxIterations) {
      changed = thinPass(0);
      changed = thinPass(1) || changed;
    }

    if (changed) {
      throw new Error(
        'Image tracing took too long. Try a smaller or simpler image.'
      );
    }

    // Build a graph from skeleton pixels. Suppress a diagonal connection
    // when an orthogonal skeleton pixel already connects that corner.
    const neighbors = new Map();
    const directions = [
      [-1, -1], [0, -1], [1, -1],
      [-1,  0],           [1,  0],
      [-1,  1], [0,  1], [1,  1]
    ];

    for (let y = 0; y < height; y++) {
      for (let x = 0; x < width; x++) {
        const index = y * width + x;
        if (!mask[index]) continue;

        const list = [];

        for (const [dx, dy] of directions) {
          const nx = x + dx;
          const ny = y + dy;

          if (nx < 0 || nx >= width || ny < 0 || ny >= height) continue;

          const next = ny * width + nx;
          if (!mask[next]) continue;

          if (dx !== 0 && dy !== 0) {
            const horizontal = y * width + nx;
            const vertical = ny * width + x;
            if (mask[horizontal] || mask[vertical]) continue;
          }

          list.push(next);
        }

        neighbors.set(index, list);
      }
    }

    if (!neighbors.size) {
      throw new Error(
        'No dark outlines found. Try a darker image or adjust the threshold.'
      );
    }

    const visitedEdges = new Set();
    const edgeKey = (a, b) => (a < b ? `${a}:${b}` : `${b}:${a}`);

    function tracePath(start, firstNext) {
      const points = [start];
      let previous = start;
      let current = firstNext;
      visitedEdges.add(edgeKey(previous, current));

      let guard = 0;

      while (guard++ <= neighbors.size + 1) {
        points.push(current);

        // Stop at endpoints and junctions.
        const adjacent = neighbors.get(current) || [];
        if (adjacent.length !== 2) break;

        const next = adjacent[0] === previous ? adjacent[1] : adjacent[0];
        const key = edgeKey(current, next);

        if (visitedEdges.has(key)) break;

        visitedEdges.add(key);
        previous = current;
        current = next;

        if (current === start) {
          points.push(current);
          break;
        }
      }

      return points;
    }

    const chains = [];

    // First trace branches from endpoints and junctions.
    for (const [index, adjacent] of neighbors) {
      if (adjacent.length === 2) continue;

      for (const next of adjacent) {
        const key = edgeKey(index, next);
        if (!visitedEdges.has(key)) {
          chains.push(tracePath(index, next));
        }
      }
    }

    // Then trace any remaining closed loops.
    for (const [index, adjacent] of neighbors) {
      for (const next of adjacent) {
        const key = edgeKey(index, next);
        if (!visitedEdges.has(key)) {
          chains.push(tracePath(index, next));
        }
      }
    }

    function simplifyRdp(points, tolerancePx) {
      if (points.length < 3 || tolerancePx <= 0) return points;

      const toleranceSq = tolerancePx * tolerancePx;
      const keep = new Uint8Array(points.length);
      keep[0] = 1;
      keep[points.length - 1] = 1;

      const stack = [[0, points.length - 1]];

      while (stack.length) {
        const [first, last] = stack.pop();
        const a = points[first];
        const b = points[last];

        const dx = b.x - a.x;
        const dy = b.y - a.y;
        const lengthSq = dx * dx + dy * dy;

        let farthest = -1;
        let maxDistanceSq = 0;

        for (let i = first + 1; i < last; i++) {
          const p = points[i];

          let t = lengthSq === 0
            ? 0
            : ((p.x - a.x) * dx + (p.y - a.y) * dy) / lengthSq;

          t = Math.max(0, Math.min(1, t));

          const nearestX = a.x + t * dx;
          const nearestY = a.y + t * dy;
          const ex = p.x - nearestX;
          const ey = p.y - nearestY;
          const distanceSq = ex * ex + ey * ey;

          if (distanceSq > maxDistanceSq) {
            maxDistanceSq = distanceSq;
            farthest = i;
          }
        }

        if (farthest >= 0 && maxDistanceSq > toleranceSq) {
          keep[farthest] = 1;
          stack.push([first, farthest], [farthest, last]);
        }
      }

      return points.filter((_, i) => keep[i]);
    }

    function simplifyChain(indices) {
      let points = indices.map(index => ({
        x: (index % width) + 0.5,
        y: Math.floor(index / width) + 0.5
      }));

      if (points.length < 3) return points;

      // Light weighted smoothing. Endpoints remain fixed, which helps
      // preserve joins where chains meet at skeleton junctions.
      for (let pass = 0; pass < smoothingPasses; pass++) {
        const smoothed = [points[0]];

        for (let i = 1; i < points.length - 1; i++) {
          const previous = points[i - 1];
          const current = points[i];
          const next = points[i + 1];

          smoothed.push({
            x: (previous.x + 2 * current.x + next.x) / 4,
            y: (previous.y + 2 * current.y + next.y) / 4
          });
        }

        smoothed.push(points[points.length - 1]);
        points = smoothed;
      }

      /*
       * Previous simplifier: remove exactly collinear points.
       * Keep this here temporarily for comparison with the smoothing +
       * RDP method above. It does not remove most raster stair-steps.
       *
       * const result = [points[0]];
       * for (let i = 1; i < points.length - 1; i++) {
       *   const a = result[result.length - 1];
       *   const b = points[i];
       *   const c = points[i + 1];
       *   const cross =
       *     (b.x - a.x) * (c.y - b.y) -
       *     (b.y - a.y) * (c.x - b.x);
       *   if (Math.abs(cross) > 0.001) result.push(b);
       * }
       * result.push(points[points.length - 1]);
       * return result;
       */

      return simplifyRdp(points, simplificationTolerance);
    }

    const pathElements = [];

    for (const chain of chains) {
      const points = simplifyChain(chain);
      if (points.length < 2) continue;

      const d = points
        .map((point, index) =>
          `${index === 0 ? 'M' : 'L'}${point.x} ${point.y}`
        )
        .join(' ');

      pathElements.push(`<path d="${d}"/>`);
    }

    if (!pathElements.length) {
      throw new Error('Could not trace any image lines.');
    }

    const svgText =
      `<svg xmlns="http://www.w3.org/2000/svg" ` +
      `width="${width}" height="${height}" ` +
      `viewBox="0 0 ${width} ${height}">` +
      `<g fill="none" stroke="#000" stroke-width="1">` +
      pathElements.join('') +
      `</g></svg>`;

    const baseName = file.name.replace(/\.[^.]+$/, '');

    return new File(
      [svgText],
      `${baseName}-centerline.svg`,
      { type: 'image/svg+xml' }
    );
  } finally {
    image.close?.();
  }
}



function isRasterImage(file) {
  return /^image\/(png|jpeg)$/i.test(file.type) ||
    /\.(png|jpe?g)$/i.test(file.name);
}

function saveGeneratedSvg() {
  if (!generatedSvgFile) return;

  const url = URL.createObjectURL(generatedSvgFile);
  const link = document.createElement('a');
  link.href = url;
  link.download = 'traced-image.svg';
  document.body.appendChild(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

async function generateSvgGcode(switchToGCodeTab = false) {
  const input = document.getElementById('svgFile');
  const message = document.getElementById('svgMessage');
  const selectedFile = input.files && input.files[0];

  if (!selectedFile) {
    message.textContent = 'Choose an SVG, JPEG, or PNG file first.';
    return;
  }


 let file;

try {
  generatedSvgFile = null;
  document.getElementById('saveSvgButton').disabled = true;

  if (isRasterImage(selectedFile)) {
    message.textContent = 'Tracing image…';

    file = await rasterFileToSvg(selectedFile, {
      pixelCap: 600_000,
      smoothingPasses: 2,
      simplificationTolerance: 0.7
    });

    generatedSvgFile = file;
    document.getElementById('saveSvgButton').disabled = false;
  } else {
    file = selectedFile;
  }


} catch (error) {
  console.error('Image conversion failed:', error);
  console.error('Stack:', error?.stack);

  message.textContent =
    'Image conversion failed: ' + (error?.message ?? String(error));

  log('Image conversion failed: ' + (error?.message ?? String(error)));
  return;
}

  if (!saveDrawingFeedRate()) return;

  try {
    if (!svgBedSize) await loadSvgBedSize();

    const width = readSvgDimension('svgWidth', svgBedSize.x, 'Width');
    if (width === null) return;

    const height = readSvgDimension('svgHeight', svgBedSize.y, 'Height');
    if (height === null) return;

    const drawingFeed = Number(
      document.getElementById('drawingFeedRate').value
    );

    const preview = document.getElementById('svgPreview');
    if (preview.dataset.url) {
      URL.revokeObjectURL(preview.dataset.url);
    }

    preview.dataset.url = URL.createObjectURL(file);
    preview.src = preview.dataset.url;
    preview.style.display = 'block';

    const editor = document.getElementById('program');
    if (editor.value.trim()) {
      const answer = confirm(
        'The G-code editor is not empty. Save/download its contents before replacing it?'
      );
      if (answer) saveFile();
    }

    message.textContent = 'Converting to G-code…';

    const tolerance = Number(
      document.getElementById('svgTolerance').value
    );

    const result = await SvgConverter.convert(
      file,
      width,
      height,
      document.getElementById('svgMode').value,
      drawingFeed,
      tolerance,
      document.getElementById('ignoreViewBoxFrame').value,
       SvgConverter.NEAREST_NEIGHBOR,
       0.2
    );

    const stats = result.stats;

    currentFrameCommands = await makeFrameCommands(
      stats.maxX,
      stats.maxY
    );

    document.getElementById('convertedFileSize').textContent =
      `${(stats.inputBytes / 1024).toFixed(1)} KB`;

    document.getElementById('convertedShapeCount').textContent =
      stats.shapeCount.toLocaleString();

    document.getElementById('convertedPoints').textContent =
      `${stats.sampledPointCount.toLocaleString()} to ` +
      `${stats.simplifiedPointCount.toLocaleString()}`;

    document.getElementById('convertedPathDataChars').textContent =
      document.getElementById('svgPathDataChars').textContent;

    document.getElementById('convertedRemoved').textContent =
      stats.removedPointCount.toLocaleString();

    document.getElementById('svgWarning').textContent =
      result.warning || '';

    editor.value = result.gcode;

    document.getElementById('gcodeLineCount').textContent =
      `G-code line count: ${stats.gcodeLineCount}`;

    updateLineNumbers();

    if (switchToGCodeTab) showTab('file');

    message.textContent = result.warning || 'G-code generated.';
    log('Generated G-code from ' + selectedFile.name);

    if (result.warning) log(result.warning);
  } catch (error) {
    message.textContent = 'SVG conversion failed: ' + error.message;
    log('SVG conversion failed: ' + error.message);
  }
}


updateLineNumbers();
refreshHelp();
refreshSettings();
setInterval(getStatus, 1000);
loadSvgBedSize();

const toleranceInput = document.getElementById('svgTolerance');
const toleranceValue = document.getElementById('svgToleranceValue');

function updateToleranceLabel() {
  toleranceValue.textContent =
    `${Number(toleranceInput.value).toFixed(2)} mm`;
}

toleranceInput.addEventListener('input', updateToleranceLabel);
updateToleranceLabel();
)JS";
