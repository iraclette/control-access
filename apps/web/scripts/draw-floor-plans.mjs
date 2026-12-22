// Draws Gldanula's floor plans as simple drawings (walls, doors, a little furniture, stairs,
// lifts) instead of publishing the architect's sheets with their text and measurements.
//
//   node scripts/draw-floor-plans.mjs
//
// Flats come from data/gldanula-floor-plans.json, the same outlines the site makes
// clickable, so the drawing and the clickable areas always match. Rooms and doors were
// traced from the architect's PDF; furniture is only decoration. Frame: 2511 x 794 px.

import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import sharp from "sharp";

const here = dirname(fileURLToPath(import.meta.url));
const W = 2511;
const H = 794;
const WALL = "#0e4158";
const ROOM = "#5f7f8f";
const LIGHT = "#8fa6b2";
const FURNITURE = "#b4c3cc";
const SHARED = "#e9eef2";

const BACK_FACADE = 91; // between the back flats and their balconies
const FRONT_FACADE = 718;
const BACK_CORRIDOR = 369; // the corridor's two walls
const FRONT_CORRIDOR = 433;
const OUTER = [[17, 91], [245, 91], [245, 25], [2359, 25], [2359, 91], [2485, 91], [2485, 775], [17, 775]];
const STAIRS = [{ x: 17, y: 91, w: 120, h: 210 }, { x: 2359, y: 91, w: 126, h: 210 }];
const LIFTS = [{ x: 137, y: 91, w: 108, h: 123 }, { x: 2262, y: 217, w: 97, h: 75 }];

const points = (pts) => pts.map(([x, y]) => `${x},${y}`).join(" ");
const line = (x1, y1, x2, y2, color, width) =>
  `<line x1="${x1}" y1="${y1}" x2="${x2}" y2="${y2}" stroke="${color}" stroke-width="${width}"/>`;

function stairs({ x, y, w, h }) {
  let out = `<rect x="${x}" y="${y}" width="${w}" height="${h}" fill="#fff" stroke="${WALL}" stroke-width="6"/>`;
  const top = y + 45;
  const bottom = y + h - 40;
  for (let t = top; t <= bottom; t += 18) out += line(x + 16, t, x + w - 16, t, LIGHT, 3);
  return out + line(x + w / 2, top, x + w / 2, bottom, WALL, 5);
}

function lift({ x, y, w, h }) {
  return (
    `<rect x="${x}" y="${y}" width="${w}" height="${h}" fill="#fff" stroke="${WALL}" stroke-width="6"/>` +
    line(x + 14, y + 14, x + w - 14, y + h - 14, LIGHT, 3) +
    line(x + w - 14, y + 14, x + 14, y + h - 14, LIGHT, 3)
  );
}

// A flat's inside, in drawing coordinates:
//   walls: [x1, y1, x2, y2]
//   doors: [hinge x, hinge y, other jamb x, other jamb y, side it opens to: "up" | "down" | "left" | "right"]
//   entrance: a door through the corridor wall, same format
//   beds: [x, y, w, h, pillow side: "left" | "right"]; sofas (back on that side too)
//   boxes: tables, kitchen counters, baths; round: [cx, cy, r]

// The two-room flat used for most of the building: bedroom and bathroom along one party
// wall, living room and kitchen along the other. `bed` is the party wall on the bedroom's
// side; `entrance` is [other jamb, hinge]; u runs from it into the flat, v from the corridor to the facade.
function standard(x0, x1, row, bed, entrance = [101, 140]) {
  const width = x1 - x0;
  const X = (u) => (bed === "left" ? x0 + u : x1 - u);
  const Y = (v) => (row === "back" ? BACK_CORRIDOR - v : FRONT_CORRIDOR + v);
  const facade = row === "back" ? BACK_CORRIDOR - BACK_FACADE : FRONT_FACADE - FRONT_CORRIDOR;
  const wall = (u1, v1, u2, v2) => [X(u1), Y(v1), X(u2), Y(v2)];
  const box = (u1, v1, u2, v2) => {
    const [ax, bx] = [X(u1), X(u2)].sort((a, b) => a - b);
    const [ay, by] = [Y(v1), Y(v2)].sort((a, b) => a - b);
    return [ax, ay, bx - ax, by - ay];
  };
  const toBed = bed;
  const away = row === "back" ? "up" : "down";
  return {
    walls: [
      wall(124, 118, 124, facade), wall(146, 118, 124, 118), // living room | bedroom
      wall(77, 118, 77, 92), wall(77, 98, 0, 98), wall(77, 60, 77, 0), // bathroom
      wall(147, 0, 147, 64), // kitchen
    ],
    doors: [
      [X(119), Y(118), X(81), Y(118), away],
      [X(77), Y(92), X(77), Y(60), toBed],
    ],
    entrance: [X(entrance[1]), Y(0), X(entrance[0]), Y(0), away],
    beds: [[...box(8, 170, 84, 233), toBed]],
    sofas: [[...box(131, 170, 163, 246), toBed]],
    boxes: [box(173, 186, 195, 230), box(153, 5, width - 5, 29), box(width - 62, 98, width - 6, 126), box(7, 7, 60, 34)],
    round: [[X(20), Y(74), 10]],
  };
}

const END_BACK = {
  walls: [[2213, 91, 2213, 222], [2192, 222, 2213, 222], [2063, 300, 2184, 300], [2184, 269, 2184, 310], [2184, 341, 2184, 369]],
  doors: [[2220, 219, 2258, 219, "up"], [2184, 310, 2184, 341, "left"]],
  entrance: [2195, 369, 2234, 369, "up"],
  beds: [[2275, 131, 76, 63, "right"]],
  sofas: [[2176, 115, 32, 76, "right"]],
  boxes: [[2142, 131, 22, 44], [2100, 271, 78, 24], [2069, 212, 56, 28], [2069, 334, 53, 28]],
  round: [[2084, 316, 10]],
};
const END_FRONT = {
  walls: [
    [2180, 433, 2180, 508], [2180, 508, 2232, 508], [2267, 508, 2275, 508], [2275, 433, 2275, 508], // utility room
    [2137, 508, 2137, 555], [2063, 535, 2137, 535], [2137, 555, 2146, 555], // bathroom
    [2184, 555, 2184, 718], [2222, 555, 2306, 555], [2306, 541, 2306, 718], // bedrooms
    [2353, 433, 2353, 553],
  ],
  doors: [[2178, 508, 2141, 508, "up"], [2267, 508, 2232, 508, "up"], [2181, 555, 2146, 555, "down"], [2188, 555, 2222, 555, "down"]],
  entrance: [2346, 433, 2307, 433, "down"],
  beds: [[2070, 612, 76, 63, "left"], [2226, 612, 76, 63, "right"]],
  sofas: [[2312, 600, 32, 76, "left"]],
  boxes: [[2354, 616, 22, 44], [2360, 438, 119, 24], [2417, 513, 62, 28], [2069, 502, 53, 28], [2186, 439, 26, 26]],
  round: [[2084, 462, 10]],
};
const START_FRONT = {
  walls: [[137, 433, 137, 481], [17, 515, 137, 515], [137, 511, 137, 522], [137, 558, 137, 718], [185, 577, 255, 577]],
  doors: [[137, 511, 137, 481, "left"], [137, 522, 137, 558, "left"]],
  entrance: [204, 433, 165, 433, "down"],
  beds: [[24, 590, 76, 63, "left"]],
  sofas: [[143, 626, 32, 76, "left"]],
  boxes: [[185, 642, 22, 44], [225, 439, 24, 132], [200, 588, 48, 28], [45, 482, 53, 28]],
  round: [[100, 452, 10]],
};
// Pairs of three-room flats that replace the first three standard ones on some floors.
const MERGED_BACK = [
  {
    walls: [
      [383, 91, 383, 275], [383, 275, 449, 275], [449, 275, 449, 250], [449, 250, 454, 250], [490, 250, 508, 250], [508, 91, 508, 258],
      [508, 297, 632, 297], [508, 297, 508, 327], [508, 358, 508, 369], [402, 325, 402, 369],
    ],
    doors: [[490, 250, 454, 250, "up"], [508, 297, 508, 258, "right"], [508, 358, 508, 327, "right"]],
    entrance: [462, 369, 423, 369, "up"],
    beds: [[428, 131, 76, 63, "right"], [514, 131, 76, 63, "left"]],
    sofas: [[346, 115, 32, 76, "right"]],
    boxes: [[314, 131, 22, 44], [280, 340, 116, 24], [252, 230, 30, 56], [596, 308, 28, 53]],
    round: [[572, 350, 10]],
  },
  {
    walls: [
      [767, 91, 767, 249], [767, 249, 775, 249], [809, 249, 897, 249], [897, 91, 897, 250], // bedroom
      [897, 287, 897, 304], [897, 291, 1024, 291], [897, 335, 897, 369], // bathroom
      [767, 297, 767, 369], [767, 297, 787, 297], [819, 297, 828, 297], [828, 297, 828, 369], // storage
    ],
    doors: [[775, 249, 809, 249, "up"], [897, 287, 897, 250, "right"], [897, 304, 897, 335, "right"], [819, 297, 787, 297, "up"]],
    entrance: [890, 369, 851, 369, "up"],
    beds: [[815, 131, 76, 63, "right"], [942, 131, 76, 63, "right"]],
    sofas: [[638, 127, 32, 76, "left"]],
    boxes: [[680, 143, 22, 44], [638, 340, 122, 24], [638, 230, 30, 56], [990, 300, 28, 53]],
    round: [[960, 350, 10]],
  },
];
const MERGED_FRONT = [
  {
    walls: [
      [144, 433, 144, 486], [150, 557, 150, 718], [150, 557, 160, 557], [197, 557, 265, 557], [265, 555, 265, 718],
      [238, 518, 357, 518], [238, 433, 238, 453], [238, 485, 238, 518],
    ],
    doors: [[160, 557, 197, 557, "down"], [265, 520, 265, 555, "right"], [238, 453, 238, 485, "right"]],
    entrance: [204, 433, 165, 433, "down"],
    beds: [[184, 604, 76, 63, "right"], [312, 604, 76, 63, "right"]],
    sofas: [[24, 604, 32, 76, "left"]],
    boxes: [[66, 620, 22, 44], [24, 439, 114, 24], [24, 505, 30, 56], [322, 459, 28, 53]],
    round: [[300, 452, 10]],
  },
  {
    walls: [
      [394, 518, 514, 518], [508, 433, 508, 453], [508, 485, 508, 518], [514, 552, 514, 718],
      [514, 557, 584, 557], [620, 557, 630, 557], [630, 557, 630, 718], [632, 433, 632, 500],
    ],
    doors: [[508, 453, 508, 485, "left"], [514, 518, 514, 552, "left"], [620, 557, 584, 557, "down"]],
    entrance: [604, 433, 565, 433, "down"],
    beds: [[400, 604, 76, 63, "left"], [520, 604, 76, 63, "left"]],
    sofas: [[726, 604, 32, 76, "right"]],
    boxes: [[692, 620, 22, 44], [638, 439, 120, 24], [700, 525, 57, 28], [364, 459, 28, 53]],
    round: [[440, 500, 10]],
  },
];

// The rooms of each flat in a row, left to right. The last seven (back) or six (front)
// flats are the same on every floor; merged rows start with a pair of bigger flats.
function interiors(row, boxes) {
  const merged = boxes.length < (row === "back" ? 8 : 9);
  const std = (box, bed, entrance) => standard(box[0], box[1], row, bed, entrance);
  if (row === "back") {
    const tail = boxes.slice(-5, -1).map((b, i) => std(b, i % 2 ? "right" : "left"));
    const head = merged ? MERGED_BACK : [std(boxes[0], "right"), std(boxes[1], "left"), std(boxes[2], "right", [119, 80])];
    return [...head, ...tail, END_BACK];
  }
  const tail = boxes.slice(-6, -1).map((b, i) => std(b, i % 2 ? "left" : "right"));
  const head = merged ? MERGED_FRONT : [START_FRONT, std(boxes[1], "right", [118, 79]), std(boxes[2], "left")];
  return [...head, ...tail, END_FRONT];
}

const DIRECTIONS = { up: [0, -1], down: [0, 1], left: [-1, 0], right: [1, 0] };

function door([hx, hy, ox, oy, side], entrance) {
  const [dx, dy] = DIRECTIONS[side];
  const size = Math.hypot(ox - hx, oy - hy);
  const [lx, ly] = [hx + dx * size, hy + dy * size];
  const sweep = dx * (oy - hy) - dy * (ox - hx) > 0 ? 1 : 0;
  return (
    (entrance ? line(hx, hy, ox, oy, "#fff", 9) : "") +
    line(hx, hy, lx, ly, ROOM, 3) +
    `<path d="M${lx} ${ly}A${size} ${size} 0 0 ${sweep} ${ox} ${oy}" fill="none" stroke="${LIGHT}" stroke-width="2"/>`
  );
}

const box = ([x, y, w, h]) => `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="4"/>`;

function bed([x, y, w, h, side]) {
  const px = side === "left" ? x + 5 : x + w - 21;
  return box([x, y, w, h]) + box([px, y + 5, 16, h / 2 - 8]) + box([px, y + h / 2 + 3, 16, h / 2 - 8]);
}

function sofa([x, y, w, h, side]) {
  const back = side === "left" ? x + 9 : x + w - 9;
  return box([x, y, w, h]) + `<path d="M${back} ${y}V${y + h}"/>`;
}

function inside(room) {
  const furniture = [
    ...room.beds.map(bed),
    ...room.sofas.map(sofa),
    ...room.boxes.map(box),
    ...room.round.map(([x, y, r]) => `<circle cx="${x}" cy="${y}" r="${r}"/>`),
  ].join("");
  return (
    `<g fill="none" stroke="${FURNITURE}" stroke-width="2.5">${furniture}</g>` +
    `<g stroke-linecap="square">${room.walls.map((w) => line(...w, ROOM, 5)).join("")}</g>` +
    room.doors.map((d) => door(d)).join("")
  );
}

function draw(flats) {
  const all = flats.map((f) => {
    const shape = f.points.map(([x, y]) => [Math.round(x * W), Math.round(y * H)]);
    const y = f.row === "back" ? BACK_FACADE : FRONT_FACADE;
    // The flat's width along its facade (corners on the outer side only).
    const xs = shape.filter((p) => (f.row === "back" ? p[1] < y : p[1] > y)).map((p) => p[0]);
    return { row: f.row, shape, y, x0: Math.min(...xs), x1: Math.max(...xs) };
  });
  const rooms = ["back", "front"].flatMap((row) => {
    const boxes = all.filter((f) => f.row === row).map((f) => [f.x0, f.x1]).sort((a, b) => a[0] - b[0]);
    const list = interiors(row, boxes);
    if (list.length !== boxes.length) throw new Error(`${row} row: ${boxes.length} flats but ${list.length} interiors`);
    return list;
  });
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${W}" height="${H}" viewBox="0 0 ${W} ${H}" stroke-linejoin="miter">
<rect width="${W}" height="${H}" fill="#fff"/>
<polygon points="${points(OUTER)}" fill="${SHARED}"/>
${all.map((f) => `<polygon points="${points(f.shape)}" fill="#fff"/>`).join("\n")}
${rooms.map(inside).join("\n")}
${all.map((f) => line(f.x0, f.y, f.x1, f.y, ROOM, 5)).join("\n")}
${all.map((f) => `<polygon points="${points(f.shape)}" fill="none" stroke="${WALL}" stroke-width="7"/>`).join("\n")}
${rooms.map((r) => door(r.entrance, true)).join("\n")}
${STAIRS.map(stairs).join("\n")}
${LIFTS.map(lift).join("\n")}
<polygon points="${points(OUTER)}" fill="none" stroke="${WALL}" stroke-width="10"/>
</svg>`;
}

const floors = JSON.parse(readFileSync(join(here, "data", "gldanula-floor-plans.json"), "utf8"));
for (const [floor, flats] of Object.entries(floors)) {
  const out = join(here, "..", "public", "projects", "gldanula", `floor-${floor}.webp`);
  const { size } = await sharp(Buffer.from(draw(flats))).webp({ quality: 90 }).toFile(out);
  console.log(`floor ${floor}: ${flats.length} flats, ${Math.round(size / 1024)} KB`);
}
