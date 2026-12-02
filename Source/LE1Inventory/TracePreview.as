function udsTraceEvent(event, detail, repeat)
{
   var movie = ei.InvCard.udsTraceRoot;
   if(!repeat && movie.udsTraceLast[event] == detail)
   {
      return;
   }
   movie.udsTraceLast[event] = detail;
   var message = detail.split("\r").join(" ").split("\n").join(" ");
   movie.udsTraceLines.push(String(++movie.udsTraceSequence) + " " + event + " " + message.substr(0,450));
   if(movie.udsTraceLines.length > 16)
   {
      movie.udsTraceLines.shift();
   }
   movie.udsPreviewTrace = movie.udsTraceLines.join("\n");
}

function udsTraceBuffs(record, kind)
{
   var effects = [];
   if(record != undefined)
   {
      var fields = udsExtraFields[kind == undefined ? record.k : kind];
      for(var i = 0; fields != undefined && i < fields.length; i++)
      {
         var field = fields[i];
         if(record[field] != undefined)
         {
            effects.push(field + "=" + record[field]);
         }
      }
   }
   return effects.length == 0 ? "-" : effects.join(",");
}

function udsTraceState(record)
{
   var data = ei.InvData;
   var mods = ei.InvMods;
   var key = mods.selKey;
   var raw = mods.open > 0 && key != undefined ? ei.InvModLines.record(mods.open,key) : undefined;
   var id = record == undefined ? "-" : record.k + ":" + record.id + "/" + record.mf + "/" + record.lv;
   var reply = raw == undefined ? "-" : raw.udsp + ":" + raw.udsView + ":" + raw.udsItem;
   return "view=" + data.member + "/" + data.slot + " slot=" + mods.open + " key=[" + key + "] ready=" + mods.ready()
      + " summary=" + mods.summary + " item=" + id + " row=" + reply
      + " buffs=" + udsTraceBuffs(record);
}

function udsTraceReceive(text)
{
   var mods = ei.InvMods;
   var reused = text != undefined && String(text) == mods.lastRaw;
   var result = mods.udsTraceReceiveOriginal.call(mods,text);
   var rows = mods.sheets;
   var count = 0;
   var buffRows = 0;
   var sample = "-";
   for(var i = 0; rows != undefined && i < rows.length; i++)
   {
      var row = rows[i];
      if(row.udsp == "1")
      {
         count++;
         if(sample == "-")
         {
            sample = row.udsView + ":" + row.udsItem;
         }
         if(udsTraceBuffs(row,row.udsKind) != "-")
         {
            buffRows++;
         }
      }
   }
   udsTraceEvent("mods-received","rows=" + (rows == undefined ? 0 : rows.length) + " previews=" + count + " buff-rows=" + buffRows
      + " summary=" + mods.summary + " cached=" + reused + " sample=" + sample,true);
   return result;
}

function udsTraceReceiveStats(items, squad, peers, cfg, view)
{
   var data = ei.InvData;
   var result = data.udsTraceReceiveStatsOriginal.call(data,items,squad,peers,cfg,view);
   var record = data.udsOriginalRecord.call(data,data.EQUIPPED);
   udsTraceEvent("stats-received",udsTraceState(record),true);
   return result;
}

function udsTraceClick(key)
{
   var result = ei.InvModList.udsTraceClickOriginal.call(ei.InvModList,key);
   var data = ei.InvData;
   udsTraceEvent("click",udsTraceState(data.udsOriginalRecord.call(data,data.EQUIPPED)),true);
   return result;
}

function udsTraceChoose(key)
{
   var data = ei.InvData;
   udsTraceEvent("install-request","key=[" + key + "] " + udsTraceState(data.udsOriginalRecord.call(data,data.EQUIPPED)),true);
   return ei.InvMods.udsTraceChooseOriginal.call(ei.InvMods,key);
}

function udsTraceRows(record, reference)
{
   var rows = ei.InvCard.udsTraceRowsOriginal.call(ei.InvCard,record,reference);
   udsTraceEvent("rows-built",udsTraceState(record),false);
   return rows;
}

function udsTraceCardDraw(card, key, fill, profile)
{
   var movie = ei.InvCard.udsTraceRoot;
   var previous = movie.udsTraceDrawing;
   if(card == ei.InvCard)
   {
      movie.udsTraceDrawing = true;
      var data = ei.InvData;
      udsTraceEvent("card-update","cache=" + (key == card.shown) + " " + udsTraceState(data.udsOriginalRecord.call(data,data.EQUIPPED)),false);
   }
   var result = ei.Card.udsTraceDrawOriginal.call(ei.Card,card,key,fill,profile);
   movie.udsTraceDrawing = previous;
   return result;
}

function udsTraceStatsDraw(clip, y, rows)
{
   var result = ei.Stats.udsTraceDrawOriginal.call(ei.Stats,clip,y,rows);
   if(ei.InvCard.udsTraceRoot.udsTraceDrawing)
   {
      var values = [];
      for(var i = 0; i < rows.length; i++)
      {
         var row = rows[i];
         values.push(row.name + "=" + row.v + (row.ref == undefined || isNaN(row.ref) ? "" : "/" + row.ref));
      }
      udsTraceEvent("stats-drawn","key=[" + ei.InvMods.selKey + "] " + values.join(","),false);
   }
   return result;
}

ei.InvCard.udsTraceRoot = _root;
// Capture enough of the last selection and draw to diagnose a stale card.
_root.udsTraceLines = [];
_root.udsTraceLast = {};
_root.udsTraceSequence = 0;
if(ei.InvCard.udsTraceRowsOriginal == undefined)
{
   ei.InvCard.udsTraceRowsOriginal = ei.InvCard.rowsFor;
   ei.InvMods.udsTraceReceiveOriginal = ei.InvMods.receive;
   ei.InvData.udsTraceReceiveStatsOriginal = ei.InvData.receiveStats;
   ei.InvModList.udsTraceClickOriginal = ei.InvModList.click;
   ei.InvMods.udsTraceChooseOriginal = ei.InvMods.choose;
   ei.Card.udsTraceDrawOriginal = ei.Card.draw;
   ei.Stats.udsTraceDrawOriginal = ei.Stats.draw;
   ei.InvCard.rowsFor = udsTraceRows;
   ei.InvMods.receive = udsTraceReceive;
   ei.InvData.receiveStats = udsTraceReceiveStats;
   ei.InvModList.click = udsTraceClick;
   ei.InvMods.choose = udsTraceChoose;
   ei.Card.draw = udsTraceCardDraw;
   ei.Stats.draw = udsTraceStatsDraw;
}
udsTraceEvent("movie-init","Enhanced Inventory preview trace active",true);
