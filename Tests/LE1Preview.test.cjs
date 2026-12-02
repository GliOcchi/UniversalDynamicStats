const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");

const script = fs.readFileSync(
    process.argv[2] ?? path.join(__dirname, "../Source/LE1Inventory/CompareAttachment.as"),
    "utf8"
);
let equipped;
let choice;
let compared;
let kind = "w";

const mods = {
    open: 0,
    summary: false,
    toggle(slot) {
        this.open = this.open === slot ? 0 : slot;
    },
    ready: () => true,
    receive(text, candidates) {
        if (text === this.lastRaw) return;
        this.lastRaw = text;
        this.summary = false;
        this.candidates = candidates;
    },
};
const card = {
    rowsFor(record, reference) {
        return stats.rowsOf(record, reference);
    },
    sections: (item) => item.testSections ?? [{ head: "Attachment", text: "Description" }],
};
const renderedLayout = { h: 45 };
const sections = {
    drawIn(clip, entries) {
        entries.forEach((entry, index) => {
            clip[`sp${index}`] = { text: entry.text, setTextFormat: (...args) => clip.formats.push(args) };
        });
        return renderedLayout;
    },
};
const root = {};
const stats = {
    makerOf: (record) => record?.makerChanges,
    rowsOf(record, reference) {
        compared = { record, reference };
        return [];
    },
};
const inventory = { EQUIPPED: -1, member: 0, slot: 1, kind: () => kind, record: () => equipped };
const globals = vm.createContext({
    _root: root,
    TextFormat: class {},
    ei: {
        Card: { tone: (delta) => delta < 0 ? 0xff4444 : 0x44dd77 },
        Sections: sections,
        InvMods: mods,
        InvCard: card,
        InvData: inventory,
        InvModLines: {
            isInstalled: (key) => key.startsWith("="),
            record: (slot, key) => mods.candidates?.[slot]?.[key],
        },
        Stats: stats,
        Config: { card: (rows) => rows.filter((row) => !row.udsExtra) },
    },
});
vm.runInContext(script, globals);
assert.equal(root.udsExtraStatsReady, true);
const wrappedRows = card.rowsFor;
vm.runInContext(script, globals);
assert.equal(card.rowsFor, wrappedRows);

function record(kind, data, number = 12) {
    return { k: kind, id: String(number), mf: "123", lv: "9", ...data };
}

function candidate(data, target = equipped) {
    return { udsp: "1", udsItem: [target.id, target.mf, target.lv].join("/"), ...data };
}

function select(key) {
    mods.selKey = key;
    choice = mods.candidates?.[mods.open]?.[key];
    return card.rowsFor(inventory.record(inventory.EQUIPPED), {});
}

for (const type of ["0", "1", "2", "3"]) {
    equipped = record("w", { t: type, dmg: "24.9", dps: "100", sec: "75.0", rof: "241", hps: ".12", sh: "24", acc: "48" });
    const first = candidate({ dmg: "31.872", dps: "127", sec: "18.0", rof: "180", hps: ".98", sh: "1", acc: "51" });
    mods.toggle(1);
    assert.equal(mods.summary, true);
    mods.receive("first opening", { 1: { explosive: first } });
    select("explosive");
    assert.equal(compared.record.dmg, "31.872");
    assert.equal(compared.reference.dmg, "24.9");
    for (const stat of ["dps", "sec", "rof", "hps", "sh", "acc"]) {
        assert.equal(compared.record[stat], first[stat]);
        assert.equal(compared.reference[stat], equipped[stat]);
    }
    assert.equal(card.sections({}, equipped).length, 1);

    // Reopening while the movie still has a full reply from the earlier load.
    mods.toggle(1);
    equipped = record("w", { t: type, dmg: "45", sh: "8" });
    mods.toggle(1);
    select("explosive");
    assert.equal(compared.record, equipped);
    assert.equal(mods.lastRaw, undefined);
    const stale = candidate({ dmg: "999" }, record("w", {}, 99));
    const detached = candidate({ udsDetached: "1", dmg: "35", dps: "140", sec: "50", sh: "3",
        udsRef_dmg: "25", udsRef_dps: "100", udsRef_sec: "68", udsRef_sh: "11" });
    const removal = candidate({ udsDetached: "1", dmg: "20", dps: "80", sec: "72", sh: "30",
        udsRef_dmg: "25", udsRef_dps: "100", udsRef_sec: "68", udsRef_sh: "11" });
    mods.receive("first opening", { 1: { explosive: detached, old: stale, "": removal } });
    select("old");
    assert.equal(compared.record, equipped);
    select("explosive");
    assert.equal(choice, detached);
    assert.equal(compared.record.dmg, "35");
    assert.equal(compared.reference.dmg, "25");
    assert.equal(compared.record.dps, "140");
    assert.equal(compared.reference.dps, "100");
    assert.equal(compared.record.sec, "50");
    assert.equal(compared.reference.sec, "68");
    assert.equal(compared.reference.sh, "11");
    assert.equal(card.sections({}, equipped)[0].head, "Upgrade Preview");
    select("");
    assert.equal(compared.record.dmg, "20");
    assert.equal(compared.record.dps, "80");
    assert.equal(compared.record.sec, "72");
    assert.equal(equipped.dmg, "45");
    mods.toggle(1);
}

// A spare copy of the installed upgrade has no simulated stat record.
equipped = record("w", { dmg: "172.4", dps: "1724", sec: "705", sh: "27" });
mods.toggle(2);
mods.receive("Hyper Rail comparison", {
    2: {
        hyperRail: { on: "0" },
        scramRail: candidate({ udsDetached: "1", dmg: "112", udsRef_dmg: "161.3" }),
    },
});
select("scramRail");
assert.equal(compared.record.dmg, "112");
select("hyperRail");
assert.equal(compared.record, equipped);
assert.equal(compared.record.dmg, "172.4");
assert.equal(compared.record.dps, "1724");
assert.equal(compared.record.sec, "705");
assert.equal(card.sections({}, equipped).length, 1);
mods.toggle(2);

equipped = record("a", { xo: "10", prot: ".85", eprot: ".80", sh: "450", esh: "475", tech: ".75", etech: ".55" });
mods.toggle(1);
mods.receive("armor", {
    1: {
        shield: candidate({ sh: "610", tech: ".55" }),
        resist: candidate({ udsDetached: "1", tech: ".50", udsRef_tech: ".70" }),
    },
});
select("shield");
assert.equal(compared.record.sh, "610");
assert.equal(compared.reference.sh, "475");
select("resist");
assert.equal(compared.record.tech, ".50");
assert.equal(compared.reference.tech, ".70");
assert.equal(compared.reference.sh, undefined);
mods.toggle(1);

equipped = record("g", { dmg: "400", udsDot: "51", udsTick: "1", udsDotTime: "5" });
mods.toggle(1);
mods.receive("grenade", {
    1: {
        cryo: candidate({ dmg: "400", udsStability: "47", udsStabilityTime: "10" }),
        fire: candidate({ udsDetached: "1", dmg: "450", udsRef_dmg: "400", udsDot: "24", udsTick: "0.5", udsDotTime: "5" }),
    },
});
const cryo = select("cryo");
assert.equal(cryo.find((row) => row.label === "Debuff Duration").v, 10);
assert.equal(cryo.find((row) => row.label === "Damage Over Time").v, 0);
const fire = select("fire");
assert.equal(fire.find((row) => row.label === "Damage Over Time").v, 48);
assert.equal(fire.find((row) => row.label === "Damage Duration").v, 5);
assert.equal(compared.reference.dmg, "400");
assert.equal(equipped.udsDot, "51");
root.udsHideExtra = true;
assert.equal(select("fire").length, 0);
assert.equal(compared.record.dmg, "450");
assert.equal(compared.reference.dmg, "400");
root.udsHideExtra = false;
assert.equal(select("fire").find((row) => row.label === "Damage Over Time").v, 48);
mods.toggle(1);

// After driving, the selected model can exist even when the party sheet is
// missing or from another item. The response belongs to the active view.
const sokolov = record("w", { t: "1" }, 25);
inventory.slot = 2;
mods.toggle(1);
const tungsten = candidate({
    udsKind: "w", udsView: "0/2", dmg: "2497.6", udsRef_dmg: "2497.6",
    udsRef_t: "1", udsRef_pel: "8", udsRef_aim: "4.7",
    udsSynth: "40", udsRef_udsDot: "21", udsRef_udsTick: "1", udsRef_udsDotTime: "5",
}, sokolov);
const shredder = candidate({
    udsKind: "w", udsView: "0/2", dmg: "2497.6", udsRef_dmg: "2497.6",
    udsRef_t: "1", udsOrganic: "40",
}, sokolov);
mods.receive("reopened after returning to the Mako", { 1: { tungsten, shredder } });
equipped = undefined;
const selectedTungsten = select("tungsten");
assert.equal(compared.record.k, "w");
assert.equal(compared.record.pel, "8");
assert.equal(compared.record.dmg, compared.reference.dmg);
assert.equal(selectedTungsten.find((row) => row.name === "udsSynth").v, 40);
assert.equal(selectedTungsten.find((row) => row.name === "udsDot").ref, 21);
assert.equal(selectedTungsten.find((row) => row.name === "udsDot").v, 0);
assert.equal(select("shredder").find((row) => row.name === "udsOrganic").v, 40);

equipped = record("w", { dmg: "100" }, 80);
select("tungsten");
assert.equal(compared.record.id, sokolov.id);
inventory.member = 1;
select("tungsten");
assert.equal(compared.record, equipped);
inventory.member = 0;
mods.toggle(1);

for (const [itemKind, slot, newEffect, oldEffect, value] of [
    ["a", 5, "udsCooldown", "udsSmash", 23],
    ["g", 8, "udsToxic", "udsStability", 65],
]) {
    kind = itemKind;
    inventory.slot = slot;
    equipped = undefined;
    mods.toggle(1);
    const sheet = candidate({
        udsKind: itemKind, udsView: "0/" + slot, [newEffect]: String(value),
        ["udsRef_" + oldEffect]: "35", udsRef_sh: "400", udsRef_dmg: "400",
    }, record(itemKind, {}));
    mods.receive(itemKind, { 1: { upgrade: sheet } });
    const rows = select("upgrade");
    assert.equal(rows.find((row) => row.name === newEffect).v, value);
    assert.equal(rows.find((row) => row.name === oldEffect).ref, 35);
    mods.toggle(1);
}

kind = "a";
equipped = record("a", { sh: "450" });
inventory.equipped = { xmods: [undefined, { info: "Field notes\n+160 Shields" }] };
globals.ei.InvModLines.shownRow = () => ({ desc: "Keeper technology\n-20% Purchase Price" });
globals.ei.InvModLines.effects = (desc) => desc.split("\n").slice(1).join(" · ");
mods.toggle(1);
mods.receive("native-only effects", { 1: {} });
select("keeper");
const effectSummary = card.sections(inventory.equipped, equipped)[0];
assert.equal(effectSummary.head, "Upgrade Effects");
assert.equal(effectSummary.text, "Installed: +160 Shields\nSelected: -20% Purchase Price");
mods.toggle(1);

equipped = record("a", { makerChanges: [{ dv: -7 }, { dv: -30 }, { dv: -10 }, { dv: 15 }] });
const negativeLines = ["Damage Protection -7%", "Shields -30", "Power Resistance -10%"];
for (const newline of ["\n", "\r", "\r\n"]) {
    const maker = { makerIcon: 1, maker: "Aldrin Labs", testSections: [
        { icon: "mf1", head: "Aldrin Labs", text: [...negativeLines, "Shield Recharge +15/s"].join(newline), sp: true },
        { icon: "mf1", head: "Aldrin Labs", text: "Manufacturer description" },
        { icon: "pr1", head: "Upgrade", text: "-20% Recharge Delay", sp: true },
    ] };
    const clip = { formats: [] };
    assert.equal(sections.drawIn(clip, card.sections(maker, equipped)), renderedLayout);
    assert.deepEqual(clip.formats.map(([start, end, format]) => [clip.sp0.text.slice(start, end), format.color]),
        negativeLines.map((line) => [line, 0xff4444]));
}

let draws = 0;
card.root = {};
card.shown = "previous-card";
card.draw = () => { ++draws; };
globals.udsRefreshExtraStats();
assert.equal(card.shown, undefined);
assert.equal(draws, 1);
console.log("LE1 preview refresh, missing and stale party sheets, and weapon, armor and grenade effects passed.");
