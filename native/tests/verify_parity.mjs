import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { baseRisk, bookCases, makeState, payoff, riskError, riskStats, validState } from "../../public/model.mjs";
import {
  hasNativeCore,
  nativeSha256,
  nativePlain,
  nativeLookupCik,
  nativeParseFredCsv,
  nativeParseTreasuryCsv,
  nativeParseOccCsv,
  nativeEvaluateRisk,
  nativeParseAwsHtml,
  nativeParseCloudHtml,
} from "./cli.mjs";

assert.equal(hasNativeCore(), true, "Compiled native/build/reflex_core_cli must exist");

// 1. SHA-256 parity
const samplePayload = JSON.stringify([["cpi-yoy@2026-01-01", "3.0"], ["cpi-yoy@2026-02-01", "2.8"]]);
const jsHash = createHash("sha256").update(samplePayload).digest("hex");
const cHash = nativeSha256(samplePayload);
assert.equal(cHash, jsHash, "SHA-256 mismatch between C and JS");

// 2. HTML plain() parity
const sampleHtml = "<div>&nbsp;Amazon &amp; <b>AWS</b> &mdash; &#x32;&#48;26 &quot;Q3&quot;</div>";
assert.equal(nativePlain(sampleHtml), 'Amazon & AWS - 2026 "Q3"', "HTML plain() mismatch");

const bookRisk = type => ({ ...baseRisk, type, symbol: "XYZ", ...bookCases[type] });
const bookResults = {
  coveredCall: { loss: 4400, profit: 600, roots: [44], prices: [[0,-4400],[44,0],[45,100],[50,600],[60,600]] },
  bullCall: { loss: 200, profit: 300, roots: [32], prices: [[25,-200],[30,-200],[32,0],[35,300],[40,300],[45,300]] },
  bearPut: { loss: 500, profit: 500, roots: [55], prices: [[40,500],[45,500],[50,500],[55,0],[60,-500],[70,-500],[80,-500]] },
  straddle: { loss: 500, profit: null, roots: [45,55], prices: [[30,1500],[40,500],[45,0],[50,-500],[55,0],[60,500],[70,1500]] },
  strangle: { loss: 400, profit: null, roots: [41,54], prices: [[25,1600],[35,600],[41,0],[43,-200],[45,-400],[47,-400],[50,-400],[54,0],[60,600],[70,1600]] }
};
for (const [type, expected] of Object.entries(bookResults)) {
  const risk = bookRisk(type);
  const stats = riskStats(risk);
  assert.equal(stats.maxLoss, expected.loss, type);
  assert.equal(stats.maxProfit, expected.profit, type);
  assert.deepEqual(stats.breakEvens, expected.roots.map(price => [price, price]));
  for (const [price, total] of expected.prices) {
    assert.equal(payoff(risk, price).total, total, type);
  }
  assert.ok(validState(JSON.parse(JSON.stringify({ ...makeState(), risk }))));
}

const partial = { ...bookRisk("coveredCall"), shares: 150 };
const lowFloor = { ...baseRisk, type: "put", putK: 205 };
const flatTail = { ...bookRisk("coveredCall"), callK: 44 };
const highCost = { ...bookRisk("straddle"), putPremium: 50 };
assert.equal(riskStats(partial).maxProfit, null);
assert.deepEqual(riskStats(lowFloor).breakEvens, [[0, 205]]);
assert.deepEqual(riskStats(flatTail).breakEvens, [[44, null]]);
assert.deepEqual(riskStats(highCost).breakEvens, [[103, 103]]);

const validRisks = [
  ...["stock", "call", "put", "collar"].map(type => ({ ...baseRisk, type })),
  ...Object.keys(bookResults).map(bookRisk),
  partial, lowFloor, flatTail, highCost,
  { ...baseRisk, type: "call", shares: 0 },
  { ...bookRisk("bullCall"), callPremium: 3.15, contracts: 3 },
  { ...bookRisk("strangle"), contracts: 2, equity: 800 }
];
for (const r of validRisks) {
  const { type } = r;
  assert.equal(riskError(r), "");
  for (const endPrice of bookResults[type]?.prices.map(([price]) => price) ?? [0, 150, 185, 200, 210, 260]) {
    const jsPf = payoff(r, endPrice);
    const jsSt = riskStats(r);
    const cRes = nativeEvaluateRisk(r, endPrice);
    assert.ok(!cRes.error, `Unexpected C risk error for ${type}: ${cRes.error}`);
    assert.ok(Math.abs(cRes.payoff.stock - jsPf.stock) < 1e-4);
    assert.ok(Math.abs(cRes.payoff.options - jsPf.options) < 1e-4);
    assert.ok(Math.abs(cRes.payoff.total - jsPf.total) < 1e-4);
    assert.ok(Math.abs(cRes.payoff.share - jsPf.share) < 1e-4);
    assert.ok(Math.abs(cRes.stats.invested - jsSt.invested) < 1e-4);
    assert.ok(Math.abs(cRes.stats.premium - jsSt.premium) < 1e-4);
    assert.ok(Math.abs(cRes.stats.cash - jsSt.cash) < 1e-4);
    assert.ok(Math.abs(cRes.stats.maxLoss - jsSt.maxLoss) < 1e-4);
    if (jsSt.maxProfit === null) assert.equal(cRes.stats.maxProfit, null);
    else assert.ok(Math.abs(cRes.stats.maxProfit - jsSt.maxProfit) < 1e-4);
    assert.equal(cRes.stats.breakEvens.length, jsSt.breakEvens.length);
    jsSt.breakEvens.forEach((range, index) => range.forEach((price, side) => {
      const actual = cRes.stats.breakEvens[index][side];
      if (price === null) assert.equal(actual, null);
      else assert.ok(actual !== null && Math.abs(actual - price) < 1e-6);
    }));
    assert.equal(cRes.stats.equityOver, jsSt.equityOver);
    assert.equal(cRes.stats.optionsOver, jsSt.optionsOver);
  }
}

for (const invalid of [
  { ...baseRisk, type: "unknown" },
  { ...bookRisk("coveredCall"), shares: 99 },
  { ...bookRisk("coveredCall"), contracts: 1.5 },
  { ...bookRisk("straddle"), putK: 49 },
  { ...bookRisk("strangle"), putK: 51 },
  { ...bookRisk("strangle"), equity: 399 },
  { ...bookRisk("bullCall"), shares: 1 },
  { ...bookRisk("bullCall"), shortK: 29 },
  { ...bookRisk("bullCall"), shortPremium: 3 },
  { ...bookRisk("bearPut"), shortPremium: -1 },
  { ...bookRisk("bearPut"), shortK: 56 },
  { ...bookRisk("bearPut"), shortK: 61 }
]) {
  assert.ok(riskError(invalid));
  assert.ok(nativeEvaluateRisk(invalid, 40).error);
}

// 4. FRED CSV + YoY parity
const fredCsv = "DATE,CPIAUCNS\n2025-01-01,310.0\n2026-01-01,319.3\n";
const yoy = nativeParseFredCsv(fredCsv, "CPIAUCNS", "2026-11-26", "yoy");
assert.equal(yoy.length, 1);
assert.equal(yoy[0].date, "2026-01-01");
assert.ok(Math.abs(yoy[0].value - 3.0) < 1e-4);

// 5. Treasury CSV parity
const ustCsv = "\"Date\",\"2 Yr\",\"10 Yr\"\n11/24/2026,4.63,4.91\n";
const curve = nativeParseTreasuryCsv(ustCsv, "2026-11-26");
assert.equal(curve.length, 1);
assert.equal(curve[0].spread, 28);

// 6. OCC CSV parity
const occCsv = "quantity,underlying,symbol,actype,porc,exchange,actdate\n200,AMZN,AMZN,C,C,CBOE,11/24/2026\n100,AMZN,AMZN,M,P,CBOE,11/24/2026\n";
const occ = nativeParseOccCsv(occCsv, "AMZN", "2026-11-24");
assert.equal(occ.valid, true);
assert.equal(occ.call, 100);
assert.equal(occ.put, 50);

// 7. CIK, AWS, Cloud HTML
assert.equal(nativeLookupCik("AMZN"), "0001018724");
const aws = nativeParseAwsHtml("<table><tr><td>Q2 2026</td><td>Q3 2026</td></tr><tr><td>AWS Segment:</td></tr><tr><td>Net sales</td><td>$42,232</td><td>$45,984</td></tr><tr><td>Operating income</td><td>$16,621</td><td>$17,773</td></tr></table>");
assert.equal(aws.length, 2);
assert.equal(aws[1].date, "2026-Q3");

const gcp = nativeParseCloudHtml("<table><tr><th>Three Months Ended September 30,</th></tr><tr><th>Seg</th><th>2025</th><th>2026</th></tr><tr><td>Revenues:</td></tr><tr><td>Google Cloud</td><td>$11,353</td><td>$15,200</td></tr></table>", "GOOGL");
assert.equal(gcp.found, true);
assert.equal(gcp.sales.length, 2);

console.log("[PASS] C11 vs JS cross-language parity verification passed (100% match)!");
