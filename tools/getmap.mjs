/*
 * getmap.mjs - downloads the map and the terrain around the goggles on the PC and puts them on the goggles.
 *   node tools/getmap.mjs                  says how large it is, downloads nothing
 *   node tools/getmap.mjs --yes            downloads it and copies it to the goggles over USB
 * --at=lat,lon   the middle (else the goggles' own GPS); --radius=5 --terrain=20 in km (else the mod's settings);
 * --out=file     into a file, not to the goggles
 * Map: OpenFreeMap (OpenMapTiles, OpenStreetMap); it allows offline areas up to 3000 tiles and 50 MB, 4 requests at a time.
 * Terrain: Mapzen's Terrain Tiles, open data on AWS.
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import https from 'node:https';
import zlib from 'node:zlib';
import { execFileSync } from 'node:child_process';

const ID = 'mjsvyat_pilot_assist', DATA = `/data/tinkerglass/data/${ID}`, TMP = `/tmp/${ID}`, FILE = 'map.pam';
const UA = 'PilotAssist-tinkerglass-mod/0.2 (+https://github.com/mjsvyat)';
const MAX_TILES = 3000, MAX_BYTES = 50e6, AT_ONCE = 4;
const arg = Object.fromEntries(process.argv.slice(2).map(a => /^--([^=]+)=?(.*)$/.exec(a)?.slice(1) ?? [a, '']));
const die = t => { console.error(t); process.exit(1); };
const sh = c => execFileSync('adb', ['shell', c], { encoding: 'utf8', maxBuffer: 1 << 24 });

const agent = new https.Agent({ keepAlive: true, maxSockets: AT_ONCE });
const ask = (url, method = 'GET') => new Promise((ok, no) => {
    https.request(url, { method, agent, headers: { 'User-Agent': UA, 'Accept-Encoding': 'gzip' }, timeout: 20000 }, r => {
        const c = [];
        r.on('data', d => c.push(d)).on('end', () => ok({ status: r.statusCode, length: +r.headers['content-length'] || 0, body: Buffer.concat(c) })).on('error', no);
    }).on('timeout', function () { this.destroy(new Error('no answer')); }).on('error', no).end();
});
async function sure(url, method) {
    for (let i = 0; ; i++) {
        try {
            const r = await ask(url, method);
            if (r.status === 200) return r;
            if (r.status === 404 || r.status === 204) return null;               /* nothing there: open sea */
            throw new Error(`HTTP ${r.status}`);
        } catch (e) { if (i === 2) throw e; await new Promise(r => setTimeout(r, 1000 * (i + 1))); }
    }
}
async function each(list, f) {
    let next = 0;
    await Promise.all(Array.from({ length: AT_ONCE }, async () => { while (next < list.length) await f(list[next++]); }));
}

const setting = (conf, key, def) => new RegExp(`^${key}=(.*)$`, 'm').exec(conf)?.[1].trim() ?? def;
let conf = '';
if (!arg.out) { try { conf = sh(`cat /data/tinkerglass/config/${ID}.conf`); } catch { die('The goggles are not connected by USB (or use --out=file)'); } }
const near = +(arg.radius || parseFloat(setting(conf, 'map_radius', '5'))) * 1000, far = +(arg.terrain || parseFloat(setting(conf, 'terrain_radius', '20'))) * 1000;
if (!(near >= 1000 && near <= 10000 && far >= near && far <= 40000)) die('The radius is 1 to 10 km for the map, up to 40 km for the terrain');

let lat, lon;
if (arg.at) [lat, lon] = arg.at.split(',').map(Number);
else {
    const log = sh('tail -c 600000 /blackbox/system/system.log | grep -a "GNSS: l"');
    const last = re => Number([...log.matchAll(re)].pop()?.[1]);
    lat = last(/ latitude: *(-?[\d.]+)/g); lon = last(/longtitude: *(-?[\d.]+)/g);
}
if (!(Math.abs(lat) <= 85 && Math.abs(lon) <= 180) || (!lat && !lon)) die("No place: the goggles' GPS has no fix yet. Use --at=lat,lon");

const tileX = z => (lon + 180) / 360 * 2 ** z;
const tileY = z => (1 - Math.asinh(Math.tan(lat * Math.PI / 180)) / Math.PI) / 2 * 2 ** z;
const metres = z => 40075016.686 * Math.cos(lat * Math.PI / 180) / 2 ** z;
const about = (await sure('https://tiles.openfreemap.org/planet')).body;
const vector = JSON.parse(about[0] === 0x1f ? zlib.gunzipSync(about) : about).tiles[0];
const list = [];
for (const [kind, z, r] of [[1, 14, near], [1, 12, near], [1, 11, far], [2, 11, far]]) {
    const d = r / metres(z), n = 2 ** z;
    for (let y = Math.max(0, Math.floor(tileY(z) - d)); y <= Math.min(n - 1, Math.floor(tileY(z) + d)); y++)
        for (let x = Math.floor(tileX(z) - d); x <= Math.floor(tileX(z) + d); x++) {
            const wx = (x + n) % n;
            const url = kind === 1 ? vector.replace('{z}', z).replace('{x}', wx).replace('{y}', y) : `https://s3.amazonaws.com/elevation-tiles-prod/terrarium/${z}/${wx}/${y}.png`;
            list.push({ kind, z, x: wx, y, url, length: 0, body: null });
        }
}
if (list.length > MAX_TILES) die(`${list.length} tiles, ${MAX_TILES} are allowed`);
await each(list, async t => { t.length = (await sure(t.url, 'HEAD'))?.length ?? 0; });
const total = list.reduce((s, t) => s + t.length, 0), of = k => (list.filter(t => t.kind === k).reduce((s, t) => s + t.length, 0) / 1e6).toFixed(1);
console.log(`Map ${near / 1000} km: ${of(1)} MB, terrain ${far / 1000} km: ${of(2)} MB, together ${(total / 1e6).toFixed(1)} MB in ${list.length} pieces`);
if (total > MAX_BYTES) die('Over 50 MB: choose a smaller radius');
if (!('yes' in arg)) { console.log('Nothing is downloaded yet. Add --yes'); process.exit(0); }

let done = 0;
await each(list, async t => { t.body = (await sure(t.url))?.body ?? null; if (++done % 20 === 0 || done === list.length) console.log(`${done} of ${list.length}`); });
const got = list.filter(t => t.body?.length);

/* the file: src/core/pack.h */
const head = Buffer.alloc(32 + got.length * 24);
head.write('PAMAP1', 0, 'latin1');
head.writeInt32LE(Math.round(lat * 1e7), 8); head.writeInt32LE(Math.round(lon * 1e7), 12);
head.writeUInt32LE(near, 16); head.writeUInt32LE(far, 20);
head.writeUInt32LE(Math.floor(Date.now() / 1000), 24); head.writeUInt32LE(got.length, 28);
let off = head.length;
got.forEach((t, i) => { [t.kind, t.z, t.x, t.y, off, t.body.length].forEach((v, k) => head.writeUInt32LE(v, 32 + i * 24 + k * 4)); off += t.body.length; });
const file = arg.out || path.join(os.tmpdir(), `pilot-assist-${process.pid}.pam`);
fs.writeFileSync(file, Buffer.concat([head, ...got.map(t => t.body)]));
if (arg.out) { console.log(`Saved: ${file}`); process.exit(0); }

const keep = setting(conf, 'keep_map', 'Until Restart') !== 'Until Restart', dir = keep ? DATA : TMP;
try {
    sh(`mkdir -p ${dir}`);
    execFileSync('adb', ['push', file, `${dir}/${FILE}.part`], { stdio: 'ignore' });
    const there = +sh(`wc -c < ${dir}/${FILE}.part`);
    if (there !== off) throw new Error(`only ${there} of ${off} bytes arrived`);
    sh(`mv ${dir}/${FILE}.part ${dir}/${FILE}; rm -f ${keep ? TMP : DATA}/${FILE}`);
    console.log(`On the goggles, ${keep ? 'until it is deleted' : 'until they are switched off'}`);
} finally { fs.rmSync(file, { force: true }); }
