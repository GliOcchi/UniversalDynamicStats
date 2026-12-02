const assert = require("node:assert/strict");
const fs = require("node:fs");
const vm = require("node:vm");

const movieScript = fs.readFileSync(process.argv[2], "utf8");
const parse = (text) => text.split("\n").map((line) => Object.fromEntries(
    line.split(";").map((pair) => pair.split("="))
));
let worn;
const data = {
    EQUIPPED: -1,
    member: 0,
    slot: 2,
    kind: () => "w",
    record: () => worn,
    receiveStats(_items, squad) { worn = parse(squad)[0]; },
};
const mods = {
    open: 1,
    ready: () => true,
    toggle(slot) { this.open = slot; },
    receive(text) { this.sheets = parse(text); this.lastRaw = text; this.summary = false; },
    choose(key) { this.installed = key; },
};
const lines = {
    isInstalled: (key) => key.startsWith("="),
    record: (slot, key) => mods.sheets?.find((row) => Number(row.v) === slot && row.mx === key),
};
const stats = {
    makerOf: (record) => record,
    rowsOf: (record, ref) => [{ name: "dmg", v: Number(record.dmg), ref: Number(ref.dmg) }],
    draw: (_clip, y, rows) => y + rows.length,
};
const invCard = { rowsFor: stats.rowsOf, sections: () => [] };
const card = {
    draw(state, key, fill) {
        if (key !== state.shown) {
            state.shown = key;
            fill({});
        }
    },
};
const config = { card: (rows) => rows.filter((row) => !row.udsExtra) };
const modList = { click(key) { mods.selKey = key; } };
const context = vm.createContext({
    _root: {},
    ei: { InvData: data, InvMods: mods, InvModLines: lines, Stats: stats, InvCard: invCard, Card: card, Config: config, InvModList: modList, Sections: { drawIn() {} } },
});
const firstRoot = context._root;
vm.runInContext(movieScript, context);

const weapon = "k=w;id=25;mf=123;lv=9;dmg=200;udsDot=21;udsTick=1;udsDotTime=5";
const reply = "v=1;mx=Tungsten;udsp=1;udsView=0/2;udsKind=w;udsItem=25/123/9;dmg=200;udsRef_dmg=200;udsSynth=40;udsRef_udsDot=21;udsRef_udsTick=1;udsRef_udsDotTime=5";
data.receiveStats("", weapon);
mods.receive(reply);
modList.click("Tungsten");
const render = (key) => card.draw(invCard, key, (clip) => {
    const result = invCard.rowsFor(data.record(-1), {});
    stats.draw(clip, 0, config.card(result, "w"));
});
render("tungsten");
assert.match(firstRoot.udsPreviewTrace, /stats-received .*buffs=udsDot=21/);
assert.match(firstRoot.udsPreviewTrace, /mods-received rows=1 previews=1 buff-rows=1/);
assert.match(firstRoot.udsPreviewTrace, /click .*key=\[Tungsten\]/);
assert.match(firstRoot.udsPreviewTrace, /stats-drawn .*udsSynth=40\/0/);

context._root = {};
vm.runInContext(movieScript, context);
assert.match(context._root.udsPreviewTrace, /^1 movie-init/);
worn = undefined;
mods.receive(reply);
modList.click("Tungsten");
render("tungsten-reopened");
assert.match(context._root.udsPreviewTrace, /click .*item=-/);
assert.match(context._root.udsPreviewTrace, /rows-built .*item=w:25\/123\/9/);
assert.match(context._root.udsPreviewTrace, /stats-drawn .*udsSynth=40\/0/);
mods.choose("Tungsten");
assert.equal(mods.installed, "Tungsten");
assert.match(context._root.udsPreviewTrace, /install-request key=\[Tungsten\]/);
assert.doesNotMatch(firstRoot.udsPreviewTrace, /install-request/);

for (let n = 0; n < 40; n++) modList.click("Tungsten");
assert.equal(context._root.udsPreviewTrace.split("\n").length, 16);
console.log("LE1 trace recorded receive, click, render, and install across two movie roots.");
