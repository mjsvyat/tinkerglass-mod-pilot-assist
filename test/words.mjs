/* words.mjs - the dictionary against the sources: nothing missing, the same %-places, every letter in every font.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
import fs from 'node:fs';
process.chdir(new URL('..', import.meta.url).pathname.replace(/^\/(\w:)/, '$1'));
const un = s => s.replace(/\\"/g, '"');
const dict = new Map([...fs.readFileSync('src/core/words.c', 'utf8').matchAll(/\{ "((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)" \}/g)].map(m => [un(m[1]), un(m[2])]));
let bad = 0;
const fail = t => { bad++; console.log(t); };
const spec = s => (s.match(/%[-+0-9.*]*[a-zA-Z%]/g) ?? []).join(' ');
for (const [e, r] of dict) if (spec(e) !== spec(r)) fail(`places differ: ${e} | ${r}`);
const used = new Set();
const skip = new Set(['mjsvyat_pilot_assist', 'status', 'cannot write the state file', '@list', '@none', 'GPS', ' }, [GET] = { ', ' }, [WIFI] = { ', '@net', '@nonet', '@again', 'scan', 'try']);
for (const f of ['src/map.c', 'src/mapfile.c', 'src/menu.c', 'src/getting.c', 'src/keys.c', 'src/pilotd.c', 'src/core/scene.c', 'src/core/find.c']) {
    const s = fs.readFileSync(f, 'utf8');
    for (const m of s.matchAll(/(?:pa_t|ask|say|none|store|row|show|short_one)\((?:[^;]*?)\);/gs)) for (const q of m[0].matchAll(/"((?:[^"\\]|\\.)*)"/g)) if (/[A-Za-z]{2}|^[NESW]$|%.*(m|km)\b/.test(q[1])) used.add(un(q[1]));
    for (const m of s.matchAll(/(?:title|\*said|note) = "([^"]+)"/g)) used.add(m[1]);
    if (f.endsWith('getting.c')) for (const m of s.matchAll(/\{ "\w+", ("[^"]+"), ("[^"]+") \}/g)) { used.add(JSON.parse(m[1])); used.add(JSON.parse(m[2])); }
    if (f.endsWith('menu.c')) {
        for (const m of s.matchAll(/^    (?:\[|\s).*\] = \{ "[A-Z]?.*$/gm)) if (/\{ "\w*", "[A-Z]/.test(m[0])) for (const q of m[0].matchAll(/"([^"]+)"/g)) used.add(q[1]);
        for (const m of s.matchAll(/^    \{ "(\w+(?: \w+)*)", "([^"]+)", \{/gm)) { used.add(m[1]); used.add(m[2]); }
        for (const m of s.matchAll(/\{ "\w+_?\w*", "([A-Z][^"]+)" \}/g)) used.add(m[1]);
    }
}
const conf = JSON.parse(fs.readFileSync('mod.json', 'utf8')).config;
for (const [k, c] of Object.entries(conf)) if (!/^page_settings$/.test(k)) { used.add(c.label); for (const o of c.options ?? []) if (!/^O4/.test(o)) used.add(o); if (c.unit && c.unit !== '%') used.add(c.unit); }
for (const u of used) if (!dict.has(u) && !skip.has(u) && !/^(%[^ ]*|, |  )+$/.test(u)) fail(`no Russian for: ${u}`);
const hints = fs.readFileSync('src/menu.c', 'utf8').match(/"[^"]*[А-я][^"]*"/g).join('');
const need = new Set([...dict.values(), hints].join(''));
for (const f of ['body', 'strong', 'small', 'title', 'map', 'line', 'stat', 'delta']) {
    const b = fs.readFileSync(`assets/${f}.tgf`), have = new Set();
    for (let i = 0; i < b.readUInt16LE(10); i++) have.add(String.fromCodePoint(b.readUInt32LE(16 + i * 20)));
    const miss = [...need].filter(c => !have.has(c) && !(c === '°' && /line|stat|delta/.test(f)));
    if (miss.length) fail(`${f}.tgf lacks: ${miss.join(' ')}`);
}
console.log(`${dict.size} texts, ${used.size} found in the sources, ${bad} faults`);
process.exit(bad ? 1 : 0);
