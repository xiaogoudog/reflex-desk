import {strategies,strategyLegs,optionsOnly,legName,bookCases,riskError,riskStats,payoff} from "./model.mjs";
import {esc,icon,fmt,sign,usd,pnl,external} from "./visuals.mjs";

const guides={
  stock:["正股基准","每股盈亏等于到期股价减去参考股价。"],
  call:["第 3 章","买入看涨增加上行敞口。正股填 0 可单独推演看涨期权。","long-call"],
  put:["第 17 章","买入看跌为对应股数设置保护价，权利金会降低组合收益。","protective-put-married-put"],
  coveredCall:["第 2 章","收取权利金，承担正股下跌风险。超过行权价后，备兑部分的收益封顶。","covered-call-buy-write"],
  collar:["第 17 章","买入低行权价看跌、卖出高行权价看涨，限制对应正股的下行损失和上行收益。","collar-protective-collar"],
  bullCall:["第 7 章","买低行权价看涨，卖高行权价看涨。上涨超过高行权价后收益封顶。","bull-call-spread-debit-call-spread"],
  bearPut:["第 22 章","买高行权价看跌，卖低行权价看跌。跌至低行权价时达到最大收益。","bear-put-spread"],
  straddle:["第 18 章","同一行权价买入看涨和看跌。到期股价恰好等于行权价时，两笔权利金全部损失。","long-straddle"],
  strangle:["第 18 章","买入低行权价看跌和高行权价看涨。到期股价落在两档之间时，两笔权利金全部损失。","long-strangle-long-combination"]
};

export function legSummary(risk){
  return strategyLegs[risk.type].map(leg=>
    `${legName(leg)} · 行权价 ${usd(risk[leg.strike])} · 权利金 ${usd(risk[leg.premium])} / 股`
  ).join("<br>");
}

export function riskInputs(risk){
  const {type}=risk;
  const field=(title,key,attrs="min='.01' step='any'")=>{
    const value=Number.isFinite(risk[key])?risk[key]:"";
    return `<label class="field"><span>${title}</span><input name="${key}" value="${value}" type="number" ${attrs} required></label>`;
  };
  const group=(title,only)=>`<optgroup label="${title}">${Object.entries(strategies)
    .filter(([key])=>optionsOnly(key)===only)
    .map(([key,name])=>`<option value="${key}" ${type===key?"selected":""}>${name}</option>`).join("")}</optgroup>`;
  const [chapter,description,source]=guides[type];
  const examples=Object.entries(bookCases).map(([key,example])=>
    `<option value="${key}">${example.ref} · ${strategies[key]}</option>`
  ).join("");
  const legs=strategyLegs[type];
  const paired=type==="straddle";
  const contractField=field(legs.length===2?"每腿张数（100 股 / 张）":"期权张数（100 股 / 张）","contracts","min='1' max='10000000' step='1'");
  const quantity=optionsOnly(type)?contractField:field("正股数量（股）","shares","min='0' step='1'");
  const quotes=paired?field("共同行权价","callK")+field("买入看涨权利金 / 股","callPremium")+field("买入看跌权利金 / 股","putPremium"):
    legs.map(leg=>field(legName(leg)+"行权价",leg.strike)+field(legName(leg)+"权利金 / 股",leg.premium)).join("");
  return `<div class="form-grid">
    <label class="field full-field"><span>推演策略</span><select name="type">${group("正股与期权",false)}${group("纯期权 · 不含正股",true)}</select></label>
    <div class="strategy-guide full-field">
      <p>${description}</p>
      <div><span>${chapter}${source?" · "+external("https://www.optionseducation.org/strategies/all-strategies/"+source,"OIC"):""}</span>
      <select id="risk-example" aria-label="载入书中示例"><option value="" disabled selected>载入书中示例</option>${examples}</select></div>
    </div>
    <label class="field"><span>标的代码</span><input type="text" name="symbol" maxlength="12" value="${esc(risk.symbol)}" required></label>
    ${field("演算账户总额（USD）","equity")}
    ${field("参考股价（USD）","spot")}${quantity}
    ${!optionsOnly(type)&&legs.length?`<div class="full-field">${contractField}</div>`:""}
    ${quotes?`<div class="full-field leg-fields form-grid"><span class="full-field">${legs.length===2?"同到期日 · 每腿等量":"期权报价"} · USD</span>${quotes}</div>`:""}
    <label class="field full-field"><span>到期时标的涨跌幅 <b class="field-amount" id="move-label">${sign(risk.move,0)}%</b></span><input name="move" type="range" min="-100" max="500" step="1" value="${risk.move}"></label>
    <label class="field full-field"><span>目标资金分配 <b id="budget-label" class="field-amount">${risk.stockBudget}% 正股 / ${100-risk.stockBudget}% 期权</b></span><input type="range" name="stockBudget" min="0" max="100" step="1" value="${risk.stockBudget}"></label>
  </div>`;
}

function expiryChart(risk,stats,chosen){
  const roots=stats.breakEvens.flat().filter(Number.isFinite);
  const anchors=[risk.spot*.8,risk.spot*1.2,chosen.end,...stats.strikes,...roots];
  const pad=(Math.max(...anchors)-Math.min(...anchors))*.1;
  const low=Math.max(0,Math.min(...anchors)-pad), high=Math.max(...anchors)+pad;
  const prices=[low,...stats.strikes.filter(price=>price>low),high];
  const points=prices.map(price=>payoff(risk,price));
  const values=points.map(point=>point.total);
  const top=Math.max(0,...values),bottom=Math.min(0,...values);
  const horizontal=price=>12+396*(price-low)/(high-low);
  const vertical=value=>12+125*(top-value)/(top-bottom||1);
  const zero=vertical(0);
  const line=points.map(point=>`${horizontal(point.end)},${vertical(point.total)}`).join(" ");
  const selected=horizontal(chosen.end);
  const range=stats.breakEvens.map(([from,to])=>to===null?`≥ ${usd(from)}`:from===to?usd(from):`${usd(from)} – ${usd(to)}`).join(" / ");
  const balance=range||"无非负平衡价";
  return `<section class="card pad section-next expiry-card">
    <div class="card-title"><h2>到期损益曲线</h2><small>组合盈亏 · USD</small></div>
    <svg viewBox="0 0 420 172" role="img" aria-label="到期股价从 ${usd(low)} 至 ${usd(high)}，盈亏平衡价 ${balance}，当前情景 ${pnl(chosen.total)}">
      <path d="M12 ${zero} H408" stroke="#91a297"/>
      ${stats.strikes.map(price=>`<path d="M${horizontal(price)} 7 V141" stroke="#c6d2c9" stroke-dasharray="4 4"/>`).join("")}
      <polygon points="12,${zero} ${line} 408,${zero}" fill="#53825c" opacity=".1"/>
      <polyline points="${line}" fill="none" stroke="#286044" stroke-linejoin="round" stroke-width="3"/>
      ${[...new Set(roots)].map(price=>`<circle cx="${horizontal(price)}" cy="${zero}" r="4.5" fill="white" stroke="#286044" stroke-width="2"/>`).join("")}
      <path d="M${selected} 7 V141" stroke="#ac622b" stroke-dasharray="3 3"/>
      <circle cx="${selected}" cy="${vertical(chosen.total)}" r="5" fill="#ad5b21" stroke="#fff" stroke-width="1.5"/>
      <g font-size="13" fill="#526459"><text x="12" y="162">${usd(low)}</text><text x="210" y="162" text-anchor="middle">到期股价</text><text x="408" y="162" text-anchor="end">${usd(high)}</text></g>
    </svg>
    <div class="curve-key"><span>当前情景 ${usd(chosen.end)}</span><span>盈亏平衡价 ${balance}</span></div>
    <dl class="readouts">
      <div><dt>到期最大亏损</dt><dd>${usd(stats.maxLoss)} <small> / ${fmt(stats.maxLoss/risk.equity*100,2)}%</small></dd></div>
      <div><dt>${stats.maxProfit!==null&&stats.maxProfit<0?"最佳到期盈亏":"到期最大收益"}</dt><dd>${stats.maxProfit===null?"上行无上限":usd(stats.maxProfit)}</dd></div>
    </dl>
  </section>`;
}

function scenarios(risk,stats,chosen){
  const prices=[chosen.end,risk.spot*.8,risk.spot,risk.spot*1.2,...stats.strikes,...stats.breakEvens.flat().filter(Number.isFinite)];
  const sorted=[...new Set(prices.map(price=>Number(price.toPrecision(13))))].sort((left,right)=>left-right);
  const rows=sorted.map(price=>{
    const picked=price===Number(chosen.end.toPrecision(13));
    const result=picked?chosen:payoff(risk,price);
    return `<tr class="${picked?"picked":""}"><td>${usd(price)}<small>${sign((price/risk.spot-1)*100,1)}%</small></td><td>${pnl(result.stock)}</td><td>${pnl(result.options)}</td><td class="${result.total<0?"loss":result.total>0?"gain":""}">${pnl(result.total)}</td></tr>`;
  });
  return `<section class="card pad section-next"><div class="card-title"><h2>情景对照</h2><small>到期盈亏 · USD</small></div><div class="table-wrap"><table class="scenario-table"><thead><tr><th>股价 / 涨跌</th><th>正股</th><th>期权</th><th>合计</th></tr></thead><tbody>${rows.join("")}</tbody></table></div></section>`;
}

export function riskResult(risk){
  const error=riskError(risk);
  if(error)return `<div class="card pad"><div class="card-title"><h2>到期情景</h2></div><p class="form-error" role="alert">${esc(error)}</p></div>`;
  const stats=riskStats(risk),chosen=payoff(risk,risk.spot*(1+risk.move/100));
  const alerts=[];
  if(stats.equityOver||stats.optionsOver)alerts.push([stats.equityOver?"正股投入":"",stats.optionsOver?"期权净支出":""].filter(Boolean).join("、")+"超过当前设定的分项预算。");
  if(["coveredCall","put","collar"].includes(risk.type)&&risk.shares>risk.contracts*100)alerts.push(`期权仅覆盖 ${risk.contracts*100} 股，另有 ${risk.shares-risk.contracts*100} 股随股价变动。`);
  if(strategyLegs[risk.type].some(leg=>leg.side<0))alerts.push("卖出腿可能提前被指派。到期股价接近行权价时，需核对实际行权与交割情况。");
  return `<section class="risk-hero">
    <div class="risk-hero-head"><span class="tag dark-tag">${esc(risk.symbol)}</span><span>${strategies[risk.type]}${risk.bookExample?" · 模拟示例":""}</span></div>
    <p>标的${risk.move===0?"持平":risk.move>0?"上涨":"下跌"} ${Math.abs(risk.move)}% 时的组合盈亏</p>
    <strong class="risk-value">${pnl(chosen.total)}</strong><span>占演算账户 ${sign(chosen.share,2)}% · 到期股价 ${usd(chosen.end)}</span>
  </section>
  ${expiryChart(risk,stats,chosen)}
  <section class="card pad section-next"><div class="card-title"><h2>资金与风险</h2>${icon("pie",19)}</div>
    <dl class="readouts"><div><dt>正股投入</dt><dd>${usd(stats.invested)}</dd></div>
    <div><dt>期权净${stats.premium<0?"收入":"支出"}</dt><dd>${usd(Math.abs(stats.premium))}</dd></div>
    <div><dt>剩余现金</dt><dd>${usd(stats.cash)}</dd></div></dl>
    ${alerts.length?`<p class="budget-alert">${alerts.join("<br>")}</p>`:""}
  </section>${scenarios(risk,stats,chosen)}`;
}
