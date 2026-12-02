// Fields shared by the native feed and Enhanced Inventory.
var udsPreviewFields = {w:["dmg","dps","sec","rof","hps","sh","acc"],a:["prot","tech","sh","srr","srd","tox"],g:["dmg","imp","rad"]};
var udsTargetFields = ["udsSynth","udsOrganic","udsBypass","udsToxic","udsDot","udsTick","udsDotTime","udsStability","udsStabilityTime","udsTargetCooldown","udsTargetCooldownTime"];
var udsExtraFields = {w:udsTargetFields.concat(["udsImpulse","udsStab","udsRecoil","udsBlast","udsScanner"]),a:["udsDelay","udsResist","udsHeal","udsMobile","udsBiotic","udsPhysics","udsCooldown","udsHazard","udsSmash"],g:udsTargetFields.concat(["udsThorian"])};
var udsStatLabels = {udsSynth:"Damage vs. Synthetics",udsOrganic:"Damage vs. Organics",udsBypass:"Shield Bypass",udsImpulse:"Weapon Force",udsStab:"Weapon Stability",udsRecoil:"Recoil Change",udsMobile:"Mobile Accuracy",udsBiotic:"Biotic Resistance Bonus",udsPhysics:"Physics Resistance",udsCooldown:"Power Cooldown Reduction",udsHazard:"Hazard Level Bonus",udsSmash:"Smash Damage Bonus",udsScanner:"Scanner Level",udsBlast:"Blast Radius",udsThorian:"Anti-Thorian Charge",udsTargetCooldown:"Target Cooldown Increase",udsTargetCooldownTime:"Cooldown Debuff Duration"};
var udsStatUnits = {udsHazard:"",udsScanner:"",udsBlast:" m",udsThorian:"",udsTargetCooldownTime:" s"};
function udsCopyRecord(record)
{
   var copy = {};
   for(var field in record)
   {
      copy[field] = record[field];
   }
   return copy;
}
function udsArmorResistance(record)
{
   return record.tox == undefined ? 0 : ei.Stats.shareStopped(record.tox);
}
// Equipped armor can carry a second set of wearer-adjusted values.
function udsWornArmor(record)
{
   if(record == undefined || record.k != "a" || record.eprot == undefined || String(record.xo).indexOf("1") < 0)
   {
      return record;
   }
   var effective = udsCopyRecord(record);
   var fields = udsPreviewFields.a;
   for(var i = 0; i < fields.length; i++)
   {
      var name = fields[i];
      if(record["e" + name] != undefined)
      {
         effective[name] = record["e" + name];
      }
   }
   return effective;
}
function udsDamagePerSecond(record)
{
   var interval = Number(record.udsTick);
   return interval > 0 ? Number(record.udsDot) / interval : 0;
}
function udsExtraRow(rows, name, label, source, refSource, hasRef, max, dec, unit, lower)
{
   var value = Number(source);
   var refValue = Number(refSource);
   if(isNaN(value))
   {
      value = 0;
   }
   if(isNaN(refValue))
   {
      refValue = 0;
   }
   rows.push({name:name,label:label,v:value,ref:hasRef ? refValue : undefined,max:Math.max(max,value,refValue),dec:dec,unit:unit,lb:lower,inf:false,udsExtra:true});
}
function udsEquipmentRows(rows, record, ref)
{
   if(_root.udsHideExtra || rows == undefined || record == undefined || udsExtraFields[record.k] == undefined)
   {
      return rows;
   }
   var current = rows.slice();
   var hasRef = ref != undefined && ref.k == record.k;
   if(!hasRef)
   {
      ref = {};
   }
   var fields = udsExtraFields[record.k];
   for(var i = 0; i < fields.length; i++)
   {
      var name = fields[i];
      if(udsStatLabels[name] != undefined && (record[name] != undefined || ref[name] != undefined))
      {
         var unit = udsStatUnits[name] == undefined ? "%" : udsStatUnits[name];
         udsExtraRow(current,name,udsStatLabels[name],record[name],ref[name],hasRef,unit == "%" ? 100 : 10,unit == "" ? 0 : 1,unit,name == "udsRecoil");
      }
   }
   if(record.k == "a")
   {
      if((record.udsDelay != undefined || ref.udsDelay != undefined) && record.srd != undefined)
      {
         udsExtraRow(current,"udsDelay","Shield Recharge Delay",record.srd,ref.srd,hasRef && ref.srd != undefined,10,1," s",true);
      }
      if((record.udsResist != undefined || ref.udsResist != undefined) && record.tox != undefined)
      {
         udsExtraRow(current,"udsResist","Toxic Resistance",udsArmorResistance(record),udsArmorResistance(ref),hasRef && ref.tox != undefined,100,0,"%",false);
      }
      if(record.udsHeal != undefined || ref.udsHeal != undefined)
      {
         udsExtraRow(current,"udsHeal","Health Regen Bonus",record.udsHeal,ref.udsHeal,hasRef,10,1,"/s",false);
      }
   }
   else
   {
      if(record.udsDot != undefined || ref.udsDot != undefined)
      {
         udsExtraRow(current,"udsDot","Damage Over Time",udsDamagePerSecond(record),udsDamagePerSecond(ref),hasRef,60,1,"/s",false);
         udsExtraRow(current,"udsDotTime","Damage Duration",record.udsDotTime,ref.udsDotTime,hasRef,10,1," s",false);
      }
      if(record.udsStability != undefined || ref.udsStability != undefined)
      {
         udsExtraRow(current,"udsStability","Target Stability Loss",record.udsStability,ref.udsStability,hasRef,100,0,"%",false);
         udsExtraRow(current,"udsStabilityTime","Debuff Duration",record.udsStabilityTime,ref.udsStabilityTime,hasRef,10,1," s",false);
      }
      if(record.udsToxic != undefined || ref.udsToxic != undefined)
      {
         udsExtraRow(current,"udsToxic","Toxic Damage Bonus",record.udsToxic,ref.udsToxic,hasRef,100,0,"%",false);
      }
   }
   return current;
}
function udsChoice()
{
   var mods = ei.InvMods;
   if(mods.open <= 0 || !mods.ready() || mods.selKey == undefined || ei.InvModLines.isInstalled(mods.selKey))
   {
      return false;
   }
   return true;
}
function udsCandidate()
{
   var mods = ei.InvMods;
   if(mods.summary || !udsChoice())
   {
      return undefined;
   }
   var candidate = ei.InvModLines.record(mods.open,mods.selKey);
   var data = ei.InvData;
   if(candidate != undefined && candidate.udsp == "1" && (candidate.udsView == undefined || candidate.udsView == data.member + "/" + data.slot))
   {
      return candidate;
   }
   return undefined;
}
function udsRecord(gameIndex)
{
   var data = ei.InvData;
   var record = data.udsOriginalRecord.call(data,gameIndex);
   if(gameIndex != data.EQUIPPED)
   {
      return record;
   }
   var candidate = udsCandidate();
   if(candidate == undefined || candidate.udsView == undefined || candidate.udsKind != data.kind() || candidate.udsItem == undefined)
   {
      return record;
   }
   if(record != undefined && candidate.udsItem == record.id + "/" + record.mf + "/" + record.lv)
   {
      return record;
   }
   // The party sheet can be missing or stale immediately after a vehicle
   // transition. The active Equipment handler sends a same-view reference.
   if(candidate.udsBaseRecord == undefined)
   {
      var ids = candidate.udsItem.split("/");
      var baseline = {k:candidate.udsKind,id:ids[0],mf:ids[1],lv:ids[2]};
      var count = 0;
      for(var key in candidate)
      {
         if(key.substr(0,7) == "udsRef_")
         {
            baseline[key.substr(7)] = candidate[key];
            count++;
         }
      }
      if(count > 0)
      {
         candidate.udsBaseRecord = baseline;
      }
   }
   return candidate.udsBaseRecord == undefined ? record : candidate.udsBaseRecord;
}
function udsSelectedUpgrade(record)
{
   var data = ei.InvData;
   if(record == undefined || udsPreviewFields[record.k] == undefined || record != data.record(data.EQUIPPED))
   {
      return undefined;
   }
   var candidate = udsCandidate();
   if(candidate != undefined && candidate.udsItem == record.id + "/" + record.mf + "/" + record.lv)
   {
      return candidate;
   }
   return undefined;
}
function udsCard(rows, kind)
{
   var visible = ei.Config.udsOriginalCard.call(ei.Config,rows,kind);
   if(visible != undefined && udsExtraFields[kind] != undefined)
   {
      for(var i = 0; i < rows.length; i++)
      {
         if(rows[i].udsExtra)
         {
            visible.push(rows[i]);
         }
      }
   }
   return visible;
}
function udsMaker(record)
{
   if(record != undefined && record.k == "a" && record.udsBase_prot != undefined)
   {
      record = udsCopyRecord(record);
      var armorFields = udsPreviewFields.a;
      for(var i = 0; i < armorFields.length; i++)
      {
         var name = armorFields[i];
         record[name] = record["udsBase_" + name];
      }
   }
   return ei.Stats.udsOriginalMaker.call(ei.Stats,record);
}
function udsRows(record, reference)
{
   var display = udsWornArmor(record);
   var ref = udsWornArmor(reference);
   var candidate = reference == undefined || reference.k == undefined ? udsSelectedUpgrade(record) : undefined;
   if(candidate != undefined)
   {
      var fields = udsPreviewFields[record.k];
      var preview = udsCopyRecord(display);
      var comparison = udsCopyRecord(display);
      var paired = candidate.udsDetached == "1";
      for(var i = 0; i < fields.length; i++)
      {
         var name = fields[i];
         var selected = candidate[name];
         var installed = candidate["udsRef_" + name];
         if(selected != undefined && installed != undefined)
         {
            preview[name] = selected;
            comparison[name] = installed;
         }
         else if(!paired && selected != undefined)
         {
            preview[name] = selected;
         }
         else if(paired || record.k == "a")
         {
            delete comparison[name];
         }
      }
      var extra = udsExtraFields[record.k];
      for(var j = 0; extra != undefined && j < extra.length; j++)
      {
         var effect = extra[j];
         preview[effect] = candidate[effect];
         comparison[effect] = candidate["udsRef_" + effect] == undefined ? display[effect] : candidate["udsRef_" + effect];
      }
      return udsEquipmentRows(ei.Stats.rowsOf(preview,comparison),preview,comparison);
   }
   var rows = display != record || ref != reference ? ei.Stats.rowsOf(display,ref == undefined ? {} : ref) : ei.InvCard.udsOriginalRows.call(ei.InvCard,record,reference);
   return udsEquipmentRows(rows,display,ref);
}
function udsSections(item, record)
{
   var sections = ei.InvCard.udsOriginalSections.call(ei.InvCard,item,record);
   for(var i = 0; i < sections.length; i++)
   {
      var section = sections[i];
      if(section.sp && section.icon == "mf" + Number(item.makerIcon) && section.head == item.maker)
      {
         section.udsMakerChanges = ei.Stats.makerOf(record);
         break;
      }
   }
   var candidate = udsSelectedUpgrade(record);
   if(candidate != undefined && candidate.udsDetached == "1")
   {
      sections = sections.slice();
      sections.unshift({head:"Upgrade Preview",text:"Comparison uses item stats without active character bonuses."});
   }
   var installedItem = ei.InvData.equipped;
   var lines = ei.InvModLines;
   if(item == installedItem && udsChoice() && lines.effects != undefined && lines.shownRow != undefined)
   {
      var slot = installedItem == undefined ? undefined : installedItem.xmods[ei.InvMods.open];
      var oldText = slot == undefined ? undefined : slot.info;
      var selected = lines.shownRow(ei.InvMods.selKey);
      var newText = selected == undefined ? undefined : selected.desc;
      var oldEffects = udsEffectSummary(oldText);
      var newEffects = udsEffectSummary(newText);
      if(oldEffects != "" || newEffects != "")
      {
         sections = sections.slice();
         var effects = [];
         if(oldEffects != "")
         {
            effects.push("Installed: " + oldEffects);
         }
         if(newEffects != "")
         {
            effects.push("Selected: " + newEffects);
         }
         sections.unshift({head:"Upgrade Effects",text:effects.join("\n"),sp:true});
      }
   }
   return sections;
}
// Keep the native wrapping and color only the manufacturer penalty lines.
function udsDrawSections(clip, sections, x, y, scale, width, spec)
{
   var layout = ei.Sections.udsOriginalDrawIn.call(ei.Sections,clip,sections,x,y,scale,width,spec);
   for(var i = 0; i < sections.length; i++)
   {
      var changes = sections[i].udsMakerChanges;
      var field = clip["sp" + i];
      if(changes == undefined || field == undefined)
      {
         continue;
      }
      var text = field.text;
      var start = 0;
      for(var j = 0; j < changes.length && start < text.length; j++)
      {
         var end = start;
         while(end < text.length && text.charAt(end) != "\r" && text.charAt(end) != "\n")
         {
            end++;
         }
         if(changes[j].dv < 0 && end > start)
         {
            var format = new TextFormat();
            format.color = ei.Card.tone(changes[j].dv);
            field.setTextFormat(start,end,format);
         }
         start = end + (text.substr(end,2) == "\r\n" ? 2 : 1);
      }
   }
   return layout;
}
function udsEffectSummary(text)
{
   if(text == undefined || String(text).indexOf("\n") < 0)
   {
      return "";
   }
   return ei.InvModLines.effects(text);
}
function udsToggle(slot)
{
   var mods = ei.InvMods;
   var previous = mods.open;
   mods.udsOriginalToggle.call(mods,slot);
   if(mods.open > 0 && previous == 0)
   {
      // Fetch a new set for the selected item's current loadout, even if this
      // movie already has a full reply from the previous visit to this slot.
      mods.lastRaw = undefined;
      mods.summary = true;
   }
}
function udsRefreshExtraStats()
{
   if(ei.InvCard.root != undefined)
   {
      ei.InvCard.shown = undefined;
      ei.InvCard.draw();
   }
}
if(ei.InvCard.udsOriginalRows == undefined)
{
   ei.InvCard.udsOriginalRows = ei.InvCard.rowsFor;
   ei.InvCard.udsOriginalSections = ei.InvCard.sections;
   ei.Sections.udsOriginalDrawIn = ei.Sections.drawIn;
   ei.Stats.udsOriginalMaker = ei.Stats.makerOf;
   ei.Config.udsOriginalCard = ei.Config.card;
   ei.InvMods.udsOriginalToggle = ei.InvMods.toggle;
   ei.InvData.udsOriginalRecord = ei.InvData.record;
   ei.InvCard.rowsFor = udsRows;
   ei.InvCard.sections = udsSections;
   ei.Sections.drawIn = udsDrawSections;
   ei.Stats.makerOf = udsMaker;
   ei.Config.card = udsCard;
   ei.InvMods.toggle = udsToggle;
   ei.InvData.record = udsRecord;
}
_root.udsExtraStatsReady = true;
