static const char SVG_CONVERTER_JS[] PROGMEM = R"SVGJS(
class SvgConverter {
  static NS = 'http://www.w3.org/2000/svg';
  static TOP_TO_BOTTOM = 'TOP_TO_BOTTOM';
  static NEAREST_NEIGHBOR = 'NEAREST_NEIGHBOR';

  static numberWithUnit(value, fallback) {
    if (!value) return fallback;
    const m = String(value).trim().match(
      /^([+-]?(?:\d+\.?\d*|\.\d+))(mm|cm|in|px|pt|pc)?$/i
    );
    if (!m) return fallback;
    const n = Number(m[1]);
    switch ((m[2] || '').toLowerCase()) {
      case 'cm': return n * 10;
      case 'in': return n * 25.4;
      case 'px': return n * 25.4 / 96;
      case 'pt': return n * 25.4 / 72;
      case 'pc': return n * 25.4 / 6;
      default: return n;
    }
  }

  static clipSegment(a, b, width, height) {
    const dx = b.x - a.x;
    const dy = b.y - a.y;
    const p = [-dx, dx, -dy, dy];
    const q = [a.x, width - a.x, a.y, height - a.y];
    let t0 = 0;
    let t1 = 1;

    for (let i = 0; i < 4; i++) {
      if (p[i] === 0) {
        if (q[i] < 0) return null;
        continue;
      }
      const r = q[i] / p[i];
      if (p[i] < 0) {
        if (r > t1) return null;
        if (r > t0) t0 = r;
      } else {
        if (r < t0) return null;
        if (r < t1) t1 = r;
      }
    }

    return [
      { x: a.x + t0 * dx, y: a.y + t0 * dy },
      { x: a.x + t1 * dx, y: a.y + t1 * dy }
    ];
  }

  static joinContinuousSegments(lines) {
    const result = [];
    let previousEnd = null;

    const parseXY = (line, command) => {
      const match = line.match(
        new RegExp(
          '^' + command +
          '\\s+X([-+]?\\d+(?:\\.\\d+)?)' +
          '\\s+Y([-+]?\\d+(?:\\.\\d+)?)\\s*$'
        )
      );

      return match
        ? { x: Number(match[1]), y: Number(match[2]) }
        : null;
    };

    // The G-code coordinates are emitted to three decimal places. Join only
    // when those emitted coordinates are exactly the same.
    const samePoint = (a, b) => a.x === b.x && a.y === b.y;

    for (let i = 0; i < lines.length;) {
      // A completed path followed by a rapid-to-start, pen-down, and first
      // drawing move can be joined if its start equals the previous endpoint.
      if (
        lines[i] === 'M5' &&
        i + 3 < lines.length &&
        lines[i + 2] === 'M3'
      ) {
        const start = parseXY(lines[i + 1], 'G0');
        const firstMove = parseXY(lines[i + 3], 'G1');

        if (start && firstMove && previousEnd && samePoint(previousEnd, start)) {
          // Omit M5, G0, and M3. The next G1 starts exactly at the current
          // position, so it continues the same drawn geometry.
          result.push(lines[i + 3]);
          previousEnd = firstMove;
          i += 4;
          continue;
        }
      }

      const g1End = parseXY(lines[i], 'G1');
      result.push(lines[i]);

      if (g1End) {
        previousEnd = g1End;
      } else if (lines[i] !== 'M5') {
        // Keep the previous endpoint across M5 so the following path can be
        // considered for joining. Other commands break the sequence.
        previousEnd = null;
      }

      i++;
    }

    return result;
  }

  static simplifyPolyline(points, tolerance = 0.15) {
    if (points.length < 3 || tolerance <= 0) return points;

    const toleranceSq = tolerance * tolerance;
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
      let maxDistanceSq = 0;
      let farthest = -1;

      for (let i = first + 1; i < last; i++) {
        const p = points[i];
        let t = lengthSq === 0
          ? 0
          : ((p.x - a.x) * dx + (p.y - a.y) * dy) / lengthSq;
        t = Math.max(0, Math.min(1, t));

        const nearestX = a.x + t * dx;
        const nearestY = a.y + t * dy;
        const distanceSq =
          (p.x - nearestX) ** 2 + (p.y - nearestY) ** 2;

        if (distanceSq > maxDistanceSq) {
          maxDistanceSq = distanceSq;
          farthest = i;
        }
      }

      if (farthest !== -1 && maxDistanceSq > toleranceSq) {
        keep[farthest] = 1;
        stack.push([first, farthest], [farthest, last]);
      }
    }

    return points.filter((_, i) => keep[i]);
  }

  static simplifyAxisAligned(points) {
    if (points.length < 3) return points;

    const result = [points[0]];
    const rounded = v => Math.round(v * 1000) / 1000;

    for (let i = 1; i < points.length; i++) {
      const next = points[i];

      if (result.length >= 2) {
        const a = result[result.length - 2];
        const b = result[result.length - 1];
        const ax = rounded(a.x), ay = rounded(a.y);
        const bx = rounded(b.x), by = rounded(b.y);
        const cx = rounded(next.x), cy = rounded(next.y);

        const horizontal =
          ay === by && by === cy && (bx - ax) * (cx - bx) >= 0;
        const vertical =
          ax === bx && bx === cx && (by - ay) * (cy - by) >= 0;

        if (horizontal || vertical) {
          result[result.length - 1] = next;
          continue;
        }
      }

      result.push(next);
    }

    return result;
  }
static parseAbsoluteLinePathData(d) {
  if (typeof d !== 'string') return null;

  const number = '[+-]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][+-]?\\d+)?';
  const commandPattern = new RegExp(
    `([ML])\\s*(${number})(?:\\s*,\\s*|\\s+)(${number})`,
    'y'
  );

  const points = [];
  let offset = 0;

  while (offset < d.length) {
    const separator = d.slice(offset).match(/^[\s,]*/);
    offset += separator ? separator[0].length : 0;
    if (offset >= d.length) break;

    commandPattern.lastIndex = offset;
    const match = commandPattern.exec(d);
    if (!match) return null;

    if (
      (points.length === 0 && match[1] !== 'M') ||
      (points.length > 0 && match[1] !== 'L')
    ) {
      return null;
    }

    points.push({ x: Number(match[2]), y: Number(match[3]) });
    offset = commandPattern.lastIndex;
  }

  return points.length >= 2 ? points : null;
}
  static orderPathsNearestNeighbor(paths, start = { x: 0, y: 0 }) {
    const remaining = paths.filter(points => points.length > 0);
    const ordered = [];
    let current = start;

    while (remaining.length) {
      let bestIndex = -1;
      let bestReverse = false;
      let bestDistanceSq = Infinity;

      for (let i = 0; i < remaining.length; i++) {
        const points = remaining[i];
        const first = points[0];
        const last = points[points.length - 1];
        const firstDistanceSq =
          (first.x - current.x) ** 2 + (first.y - current.y) ** 2;
        const lastDistanceSq =
          (last.x - current.x) ** 2 + (last.y - current.y) ** 2;

        if (firstDistanceSq < bestDistanceSq) {
          bestIndex = i;
          bestReverse = false;
          bestDistanceSq = firstDistanceSq;
        }

        const closed =
          Math.hypot(first.x - last.x, first.y - last.y) < 0.001;

        if (!closed && lastDistanceSq < bestDistanceSq) {
          bestIndex = i;
          bestReverse = true;
          bestDistanceSq = lastDistanceSq;
        }
      }

      const [points] = remaining.splice(bestIndex, 1);
      const chosen = bestReverse ? [...points].reverse() : points;
      ordered.push(chosen);
      current = chosen[chosen.length - 1];
    }

    return ordered;
  }

    // Return the longest circular run starting at `start` that stays within
  // the configured radial error. Because SVG Y increases downward, a
  // negative SVG-angle sweep maps to a clockwise G-code arc (G2).
  static fitArc(points, start, tolerance) {
    const circleThrough = (a, b, c) => {
      const d = 2 * (
        a.x * (b.y - c.y) +
        b.x * (c.y - a.y) +
        c.x * (a.y - b.y)
      );
      if (Math.abs(d) < 1e-9) return null;

      const aa = a.x * a.x + a.y * a.y;
      const bb = b.x * b.x + b.y * b.y;
      const cc = c.x * c.x + c.y * c.y;

      const x = (
        aa * (b.y - c.y) +
        bb * (c.y - a.y) +
        cc * (a.y - b.y)
      ) / d;

      const y = (
        aa * (c.x - b.x) +
        bb * (a.x - c.x) +
        cc * (b.x - a.x)
      ) / d;

      return {
        x,
        y,
        r: Math.hypot(a.x - x, a.y - y)
      };
    };

    let best = null;

    for (let end = start + 2; end < points.length; end++) {
      const first = points[start];
      const last = points[end];

      const chordDx = last.x - first.x;
      const chordDy = last.y - first.y;
      const chordLength = Math.hypot(chordDx, chordDy);

      if (chordLength < 1e-6) continue;

      // Reject runs whose sampled points remain too close to the straight
      // endpoint chord. This is the main protection against fitting a
      // large-radius circle to a vertical or horizontal line.
      let maxChordDeviation = 0;

      for (let i = start + 1; i < end; i++) {
        const p = points[i];
        const cross =
          chordDx * (first.y - p.y) -
          chordDy * (first.x - p.x);

        const deviation = Math.abs(cross) / chordLength;
        maxChordDeviation = Math.max(
          maxChordDeviation,
          deviation
        );
      }

      // Points and tolerance are in plotted millimeters.
      // 0.04 mm is a conservative starting value for traced lines.
      const minArcDeviation = Math.max(0.04, tolerance * 0.5);

      if (maxChordDeviation < minArcDeviation) continue;

      const mid = Math.floor((start + end) / 2);
      const circle = circleThrough(
        first,
        points[mid],
        last
      );

      if (!circle || circle.r < 0.01) continue;

      let maxError = 0;
      let direction = 0;
      let sweep = 0;
      let valid = true;

      let previousAngle = Math.atan2(
        first.y - circle.y,
        first.x - circle.x
      );

      for (let i = start + 1; i <= end; i++) {
        const p = points[i];

        maxError = Math.max(
          maxError,
          Math.abs(
            Math.hypot(
              p.x - circle.x,
              p.y - circle.y
            ) - circle.r
          )
        );

        const angle = Math.atan2(
          p.y - circle.y,
          p.x - circle.x
        );

        let delta = angle - previousAngle;

        while (delta > Math.PI) {
          delta -= 2 * Math.PI;
        }

        while (delta < -Math.PI) {
          delta += 2 * Math.PI;
        }

        if (Math.abs(delta) > 1e-5) {
          const sign = Math.sign(delta);

          if (direction && sign !== direction) {
            valid = false;
          }

          direction = sign;
        }

        sweep += delta;
        previousAngle = angle;
      }

      if (
        valid &&
        maxError <= tolerance &&
        Math.abs(sweep) >= 0.01 &&
        Math.abs(sweep) < 2 * Math.PI - 0.01
      ) {
        best = {
          end,
          center: circle,
          clockwise: sweep < 0
        };
      }
    }

    return best;
  }

static appendPathGcode(
  out, points, drawingFeed, feedState,
  arcEnabled, arcToleranceMm, arcMinSegments,
  arcEligible = true
) {
    const fmt = n => (Object.is(n, -0) ? 0 : n).toFixed(3);

    const emit = line => {
      if (!feedState.written) {
        out.push(`${line} F${Math.round(drawingFeed)}`);
        feedState.written = true;
      } else {
        out.push(line);
      }
    };

    let i = 0;
    while (i < points.length - 1) {
    const arc = arcEnabled && arcEligible
  ? SvgConverter.fitArc(points, i, arcToleranceMm)
  : null; 

      if (arc && arc.end - i >= arcMinSegments) {
        const start = points[i];
        const end = points[arc.end];
        const command = arc.clockwise ? 'G2' : 'G3';
        const ij =
          `I${fmt(arc.center.x - start.x)} J${fmt(arc.center.y - start.y)}`;

        emit(`${command} X${fmt(end.x)} Y${fmt(end.y)} ${ij}`);
        i = arc.end;
      } else {
        const end = points[i + 1];
        emit(`G1 X${fmt(end.x)} Y${fmt(end.y)}`);
        i++;
      }
    }
  }


  /**
  Identify that straignt line runs (diagnoal) are processed correctly.
  **/
static simplifyStraightRuns(points, toleranceMm = 0.5) {
  if (points.length < 3 || toleranceMm <= 0) return points;

  const result = [points[0]];
  const toleranceSq = toleranceMm * toleranceMm;

  for (let i = 1; i < points.length - 1;) {
    const start = result[result.length - 1];
    let endIndex = i + 1;
    let farthestIndex = -1;
    let farthestDistanceSq = 0;

    for (; endIndex < points.length; endIndex++) {
      const end = points[endIndex];
      const dx = end.x - start.x;
      const dy = end.y - start.y;
      const lengthSq = dx * dx + dy * dy;

      if (lengthSq < 1e-8) continue;

      let maxDistanceSq = 0;
      let farthest = -1;

      for (let j = i; j < endIndex; j++) {
        const p = points[j];
        const t = Math.max(
          0,
          Math.min(
            1,
            ((p.x - start.x) * dx +
             (p.y - start.y) * dy) / lengthSq
          )
        );

        const ex = p.x - (start.x + t * dx);
        const ey = p.y - (start.y + t * dy);
        const distanceSq = ex * ex + ey * ey;

        if (distanceSq > maxDistanceSq) {
          maxDistanceSq = distanceSq;
          farthest = j;
        }
      }

      if (maxDistanceSq <= toleranceSq) {
        farthestIndex = endIndex;
        farthestDistanceSq = maxDistanceSq;
        continue;
      }

      break;
    }

    if (farthestIndex > i) {
      result.push(points[farthestIndex]);
      i = farthestIndex + 1;
    } else {
      result.push(points[i]);
      i++;
    }
  }

  if (
    result[result.length - 1] !==
    points[points.length - 1]
  ) {
    result.push(points[points.length - 1]);
  }

  return result;
}

static parseAbsoluteLinePathData(d) {
  const number = '[+-]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][+-]?\\d+)?';
  const command = new RegExp(
    `([ML])\\s*(${number})(?:\\s*,\\s*|\\s+)(${number})`,
    'iy'
  );

  const points = [];
  let offset = 0;
  let match;

  while (offset < d.length) {
    // The raster tracer emits explicit M/L commands and whitespace between
    // them. Accept only that format; let other SVG path syntax use sampling.
    const separator = d.slice(offset).match(/^[\s,]*/)[0];
    offset += separator.length;
    if (offset >= d.length) break;

    command.lastIndex = offset;
    match = command.exec(d);
    if (!match) return null;

    points.push({ x: Number(match[2]), y: Number(match[3]) });
    offset = command.lastIndex;

    if (points.length === 1 && match[1].toUpperCase() !== 'M') {
      return null;
    }
  }

  return points.length >= 2 ? points : null;
}

  /**
   * G2 and G3 command circular arcs in the XY plane. G2 is clockwise and G3
   * is counterclockwise when viewed from above the XY plane. I and J specify
   * the arc center offsets from the start point in the usual relative-center
   * convention.
   *
   * SVG Y increases downward, opposite to the usual Cartesian G-code Y axis.
   * Consequently, a negative sweep measured in SVG coordinates maps to G2,
   * and a positive sweep maps to G3. Firmware dialects can differ, so confirm
   * how yours interprets I/J offsets and arc direction.
   *
   * When arcEnabled is false, this converter emits G1 drawing moves instead.
   */
    static async convert(
    file,
    width,
    height,
    mode,
    drawingFeed,
    simplifyTolerance = 0.15,
    ignoreViewBoxFrame = false,
    pathOrder = SvgConverter.TOP_TO_BOTTOM,
    maxSampleSpacingMm = 0.2,
    arcEnabled = true,
    arcToleranceMm = 0.08,
    arcMinSegments = 3
  ) {
    let maxX = 0;
    let maxY = 0;

    if (!Number.isFinite(simplifyTolerance) || simplifyTolerance < 0) {
      throw new Error('Simplification tolerance must be zero or greater.');
    }
    if (!Number.isFinite(arcToleranceMm) || arcToleranceMm < 0) {
      throw new Error('Arc tolerance must be zero or greater.');
    }
    if (!Number.isInteger(arcMinSegments) || arcMinSegments < 2) {
      throw new Error('Arc minimum segments must be an integer of at least 2.');
    }
    if (!Number.isFinite(maxSampleSpacingMm) || maxSampleSpacingMm <= 0) {
      throw new Error('Maximum sample spacing must be greater than zero.');
    }

    let sampledPointCount = 0;
    let simplifiedPointCount = 0;
    const source = await file.text();
    const doc = new DOMParser().parseFromString(source, 'image/svg+xml');

    if (doc.querySelector('parsererror')) {
      throw new Error('Could not parse this SVG file.');
    }

    const root = doc.documentElement;
    if (!root || root.localName !== 'svg') {
      throw new Error('The file does not contain an SVG document.');
    }

    const viewBoxText = root.getAttribute('viewBox');
    let vb;

    if (viewBoxText) {
      const values = viewBoxText.trim().split(/[\s,]+/).map(Number);
      if (
        values.length !== 4 ||
        values.some(v => !Number.isFinite(v)) ||
        values[2] <= 0 ||
        values[3] <= 0
      ) {
        throw new Error('The SVG has an invalid viewBox.');
      }
      vb = { x: values[0], y: values[1], w: values[2], h: values[3] };
    } else {
      const w = SvgConverter.numberWithUnit(root.getAttribute('width'), 0);
      const h = SvgConverter.numberWithUnit(root.getAttribute('height'), 0);
      if (w <= 0 || h <= 0) {
        throw new Error('SVG needs a viewBox or explicit width and height.');
      }
      vb = { x: 0, y: 0, w, h };
    }

    const physicalW = SvgConverter.numberWithUnit(
      root.getAttribute('width'), vb.w
    );
    const physicalH = SvgConverter.numberWithUnit(
      root.getAttribute('height'), vb.h
    );

    let scale = 1;
    if (mode === 'fit') {
      scale = Math.min(width / physicalW, height / physicalH);
    }

    const drawnW = physicalW * scale;
    const drawnH = physicalH * scale;
    const offsetX = (width - drawnW) / 2;
    const offsetY = (height - drawnH) / 2;

    const host = document.createElementNS(SvgConverter.NS, 'svg');
    host.setAttribute('viewBox', `${vb.x} ${vb.y} ${vb.w} ${vb.h}`);
    host.setAttribute('width', '1000');
    host.setAttribute('height', '1000');
    host.style.cssText =
      'position:fixed;left:-2000px;top:-2000px;width:1000px;height:1000px';
    document.body.appendChild(host);

    const imported = document.importNode(root, true);
    host.appendChild(imported);
    const rootMatrix = imported.getScreenCTM();

    if (!rootMatrix) {
      host.remove();
      throw new Error('Could not read SVG transforms.');
    }

    const inverse = rootMatrix.inverse();
    const allDrawable = [
      ...imported.querySelectorAll(
        'path,line,polyline,polygon,rect,circle,ellipse'
      )
    ];

    const closeTo = (a, b, tolerance = 0.01) =>
      Math.abs(a - b) <= tolerance;

    const drawable = allDrawable.filter(shape => {
      if (!ignoreViewBoxFrame || shape.localName !== 'rect') return true;

      const x = Number(shape.getAttribute('x') || 0);
      const y = Number(shape.getAttribute('y') || 0);
      const w = Number(shape.getAttribute('width'));
      const h = Number(shape.getAttribute('height'));

      const matchesViewBox =
        Number.isFinite(w) &&
        Number.isFinite(h) &&
        closeTo(x, vb.x) &&
        closeTo(y, vb.y) &&
        closeTo(w, vb.w) &&
        closeTo(h, vb.h);

      return !matchesViewBox;
    });

    if (!drawable.length) {
      host.remove();
      throw new Error('No supported drawing shapes were found in the SVG.');
    }

    const paths = [];
    let unsupported = false;

    try {
      for (const shape of drawable) {
        if (
          typeof shape.getTotalLength !== 'function' ||
          typeof shape.getPointAtLength !== 'function'
        ) {
          unsupported = true;
          continue;
        }

        let length;
        try {
          length = shape.getTotalLength();
        } catch (_) {
          unsupported = true;
          continue;
        }
        if (!Number.isFinite(length) || length <= 0) continue;

/*
 * Determine arc eligible....
 */
        let arcEligible =
        shape.localName === 'circle' ||
        shape.localName === 'ellipse';

      if (shape.localName === 'path') {
        const pathData = shape.getAttribute('d') || '';
        arcEligible = /[CcSsQqTtAa]/.test(pathData);
      }

      if (shape.localName === 'rect') {
        const rx = Number(shape.getAttribute('rx') || 0);
        const ry = Number(shape.getAttribute('ry') || 0);
        arcEligible = rx > 0 || ry > 0;
      }

      /* 
      end arc eligiblity
      */
const mmPerSvgUnitX = physicalW / vb.w * scale;
const mmPerSvgUnitY = physicalH / vb.h * scale;
const plottedMmPerSvgUnit = Math.max(
  mmPerSvgUnitX,
  mmPerSvgUnitY
);
const steps = Math.max(
  1,
  Math.min(
    10000,
    Math.ceil(length * plottedMmPerSvgUnit / maxSampleSpacingMm)
  )
);

const shapeMatrix = shape.getScreenCTM();
if (!shapeMatrix) {
  unsupported = true;
  continue;
}
/*
*Sampling begin
*/
       const sourceVertices = shape.localName === 'path'
        ? SvgConverter.parseAbsoluteLinePathData(shape.getAttribute('d') || '')
        : null;

      const samplePoints =
        sourceVertices ??
        Array.from(
          { length: steps + 1 },
          (_, i) => shape.getPointAtLength(length * i / steps)
      );

      const points = samplePoints.map(p => {
        const screenPoint =
          new DOMPoint(p.x, p.y).matrixTransform(shapeMatrix);
        const q = screenPoint.matrixTransform(inverse);

        return {
          x: (q.x - vb.x) * physicalW / vb.w * scale + offsetX,
          y: (q.y - vb.y) * physicalH / vb.h * scale + offsetY
        };
      });

      sampledPointCount += points.length;

      const cleaned = SvgConverter.simplifyAxisAligned(points);
      const simplified = SvgConverter.simplifyPolyline(
        cleaned, simplifyTolerance
      );

      simplifiedPointCount += simplified.length;
      paths.push({ points: simplified, arcEligible });
      }
    } finally {
      host.remove();
    }
/*
sampling end
*/

    if (!paths.length) {
      throw new Error('No usable paths were found in the SVG.');
    }

    const out = ['G21', 'G90', 'M5'];
    let drawnSegments = 0;
    const feedState = { written: false };

    let pathsToDraw = paths;

    if (pathOrder === SvgConverter.NEAREST_NEIGHBOR) {
      // The ordering helper accepts point arrays and may return reversed
      // copies. Match those arrays back to their path metadata by endpoint
      // point-object identity so arc eligibility is preserved.
      const orderedPointArrays = SvgConverter.orderPathsNearestNeighbor(
        paths.map(path => path.points)
      );

      pathsToDraw = orderedPointArrays.map(orderedPoints => {
        let sourcePath = paths.find(
          path => path.points === orderedPoints
        );

        if (!sourcePath && orderedPoints.length > 0) {
          sourcePath = paths.find(path =>
            path.points.length === orderedPoints.length &&
            path.points[0] === orderedPoints[orderedPoints.length - 1] &&
            path.points[path.points.length - 1] === orderedPoints[0]
          );
        }

        return {
          points: orderedPoints,
          arcEligible: sourcePath ? sourcePath.arcEligible : false
        };
      });
    }

    const samePoint = (a, b, tolerance = 0.01) =>
      Math.hypot(a.x - b.x, a.y - b.y) < tolerance;

    for (const path of pathsToDraw) {
      const points = path.points;
      let run = [];

      const flushRun = () => {
        if (run.length < 2) {
          run = [];
          return;
        }

        const start = run[0];
        out.push(
          `G0 X${start.x.toFixed(3)} Y${start.y.toFixed(3)}`,
          'M3'
        );

        SvgConverter.appendPathGcode(
          out,
          run,
          drawingFeed,
          feedState,
          arcEnabled,
          arcToleranceMm,
          arcMinSegments,
          path.arcEligible
        );

        drawnSegments += run.length - 1;
        out.push('M5');
        run = [];
      };

      for (let i = 1; i < points.length; i++) {
        const clipped = SvgConverter.clipSegment(
          points[i - 1], points[i], width, height
        );

        if (!clipped) {
          flushRun();
          continue;
        }

        const [a, b] = clipped;
        if (Math.hypot(b.x - a.x, b.y - a.y) < 0.001) continue;

        maxX = Math.max(maxX, a.x, b.x);
        maxY = Math.max(maxY, a.y, b.y);

        if (run.length === 0) {
          run = [a, b];
        } else if (samePoint(run[run.length - 1], a)) {
          run.push(b);
        } else {
          flushRun();
          run = [a, b];
        }
      }

      flushRun();
    }

    out.push('M30');

    if (!drawnSegments) {
      throw new Error('Nothing from this SVG falls inside the plot area.');
    }

    const optimizedOut = arcEnabled
      ? out
      : SvgConverter.joinContinuousSegments(out);

    return {
      gcode: optimizedOut.join('\n'),
      warning: unsupported
        ? 'Some SVG shapes were skipped because they could not be converted.'
        : '',
      stats: {
        inputBytes: file.size,
        shapeCount: drawable.length,
        sampledPointCount,
        simplifiedPointCount,
        removedPointCount: sampledPointCount - simplifiedPointCount,
        simplifyTolerance,
        gcodeLineCount: optimizedOut.length,
        maxX: Number(maxX.toFixed(3)),
        maxY: Number(maxY.toFixed(3))
      }
    };
  }
}
)SVGJS";
